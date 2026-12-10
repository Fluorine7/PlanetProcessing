#include "processing_session.h"
#include "catalog.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

QString ProcessingSession::standardLogDirectory(){
#ifdef Q_OS_MACOS
    return QDir::home().filePath("Library/Logs/PlanetProcessing");
#else
    return QDir(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation)).filePath("PlanetProcessing/Logs");
#endif
}

ProcessingSession::ProcessingSession(const QString& path,const QString& logFolder)
    : settingsPath(path), files(QDir::temp().filePath("PlanetProcessing-XXXXXX")),
      logDirectory(logFolder.isEmpty()?QFileInfo(path).absoluteDir().filePath("Logs"):logFolder) {
    if(!files.isValid()||!QDir().mkpath(logDirectory))return;
    const auto name="处理日志 "+QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss");
    for(int number=1;;++number){
        const auto suffix=number==1?QString():QString(" (%1)").arg(number);
        journal.setFileName(QDir(logDirectory).filePath(name+suffix+".log"));
        if(journal.open(QIODevice::WriteOnly|QIODevice::NewOnly)||!QFileInfo::exists(journal.fileName()))break;
    }
}

QString ProcessingSession::log(const QString& message){
    const auto line=QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss")+"  "+message;
    if(journal.isOpen()){
        journal.write((line+'\n').toUtf8());
        journal.flush();
    }
    return line;
}

bool ProcessingSession::contains(const QString& path) const{
    if(path.isEmpty()||!files.isValid())return false;
    const QFileInfo item(path);
    // A save dialog can point to a new file in a symlinked directory.
    auto absolute=item.canonicalFilePath();
    if(absolute.isEmpty()){
        const auto parent=item.absoluteDir().canonicalPath();
        absolute=parent.isEmpty()?item.absoluteFilePath():QDir(parent).filePath(item.fileName());
    }
    const auto relative=QDir(QDir(files.path()).canonicalPath()).relativeFilePath(absolute);
    return !QDir::isAbsolutePath(relative)&&relative!=".."&&!relative.startsWith("../");
}

namespace {
QString logValue(const QJsonValue& value,const ProcessingSession& session){
    if(value.isBool())return value.toBool()?"启用":"关闭";
    if(value.isArray()){
        QStringList items;
        for(const auto item:value.toArray())items<<logValue(item,session);
        return items.join("、");
    }
    if(value.isObject()){
        const auto object=value.toObject();
        QStringList items;
        for(auto it=object.begin();it!=object.end();++it)items<<it.key()+"="+logValue(it.value(),session);
        return items.join("，");
    }
    const auto text=value.toVariant().toString();
    if(QDir::isAbsolutePath(text)&&session.contains(text))return QFileInfo(text).fileName()+"（临时）";
    return text;
}

QString jobDetails(const QJsonObject& job,const ProcessingSession& session){
    const auto id=job.value("tool").toString();
    const auto* tool=findTool(id);
    QStringList lines{tool?tool->name:id,"  输入  "+logValue(job.value("input"),session),
                      "  输出  "+logValue(job.value("output"),session)};
    auto params=job.value("parameters").toObject();
    if(tool)for(const auto& field:tool->fields){
        const auto value=params.take(field.key);
        auto display=logValue(value,session);
        if(display.isEmpty())continue;
        if(!field.choiceLabels.isEmpty()){
            auto values=field.multiple?display.split(field.selectionSeparator,Qt::SkipEmptyParts):QStringList{display};
            for(auto& choice:values)choice=field.choiceLabels.value(field.choices.indexOf(choice),choice);
            display=values.join("、");
        }
        lines<<"  "+field.label+"  "+display;
    }
    static const QHash<QString,QString> labels{{"channel-source","通道来源"},{"excluded","排除帧（从 0 起）"},
        {"excluded-source","排除帧所属素材"},{"extra-percentages","其他叠加比例（%）"}};
    for(auto it=params.begin();it!=params.end();++it){
        const auto display=logValue(it.value(),session);
        if(!display.isEmpty())lines<<"  "+labels.value(it.key(),it.key())+"  "+display;
    }
    return lines.join('\n');
}
}

ProcessingSession::~ProcessingSession(){
    if(!files.isValid())return;
    if(journal.isOpen()){
        // Preserve job parameters and native engine logs without retaining image data.
        const QDir jobs(files.filePath("results"));
        bool first=true;
        for(const auto& entry:jobs.entryInfoList(QDir::Dirs|QDir::NoDotAndDotDot|QDir::NoSymLinks,QDir::Name)){
            const QDir job(entry.absoluteFilePath());
            QFile manifest(job.filePath("process.json"));
            if(!manifest.open(QIODevice::ReadOnly))continue;
            const auto record=QJsonDocument::fromJson(manifest.readAll());
            if(!record.isObject())continue;
            if(first){journal.write("\n本次处理明细\n");first=false;}
            const auto started=QFileInfo(manifest).lastModified().toString("yyyy-MM-dd HH:mm:ss");
            journal.write((started+"  "+jobDetails(record.object(),*this)+'\n').toUtf8());
            const auto output=record.object().value("output").toString();
            if(!QFileInfo(output).isDir()||!contains(output))continue;
            const QDir folder(output);
            for(const auto& file:folder.entryInfoList({"*.log"},QDir::Files|QDir::NoSymLinks)){
                QFile engineLog(file.absoluteFilePath());
                if(!engineLog.open(QIODevice::ReadOnly))continue;
                journal.write(("  引擎日志  "+file.fileName()+'\n').toUtf8());
                while(!engineLog.atEnd()){
                    const auto chunk=engineLog.read(65536);
                    if(chunk.isEmpty())break;
                    journal.write(chunk);
                }
                journal.write("\n");
            }
        }
    }
    if(files.remove())log("已清理本次会话的临时文件");
    else log("清理临时目录失败  "+files.path());
}
