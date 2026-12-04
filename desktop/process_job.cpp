#include "process_job.h"
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QTimer>
#include <QUuid>

QString parameterProblem(const Tool& tool,const QVariantMap& params){
    const bool local=tool.engine==Engine::Script&&params.value("selection")=="对齐点局部择优";
    const bool reuse=tool.engine==Engine::Script&&!local&&!params.value("ranking").toString().isEmpty();
    if(!reuse&&params.contains("last") && params["last"].toInt()!=-1 && params["last"].toInt()<params["first"].toInt())
        return "末帧必须大于或等于起始帧";
    for(const auto& f:tool.fields)if(f.file){
        if(local&&f.key=="ranking")continue;
        const auto path=params[f.key].toString();
        if(path.isEmpty()){if(f.required)return "请选择"+f.label;continue;}
        if(!acceptsFile(f,path))return f.label+"的文件不存在或类型不兼容";
    }
    for(const auto& f:tool.fields)if(f.multiple&&params.value(f.key,f.initial).toString().isEmpty())
        return "请至少选择一个"+f.label;
    return {};
}
QString prepareJob(const Tool& tool,const QString& input,const QVariantMap& params,bool copy,
                   const QString& root,QString& job,QString& output){
    if(!accepts(tool,input))return tool.name+" 无法处理此类型的素材";
    const auto problem=parameterProblem(tool,params);if(!problem.isEmpty())return problem;
    for(const auto& field:tool.fields)if(field.sequenceFile&&isSequence(params.value(field.key).toString())&&!isSequence(input))
        return field.label+"是录像或序列，请使用同类主素材";
    const auto name=QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss-zzz")+"-"+tool.id+"-"+QUuid::createUuid().toString(QUuid::Id128).left(8);
    job=QDir(root).absoluteFilePath(name);
    if(!QDir().mkpath(job))return "无法创建结果目录";
    output=outputPath(tool,job,input,params);
    QJsonObject record{{"tool",tool.id},{"input",input},{"parameters",QJsonObject::fromVariantMap(params)},
                       {"createCopy",copy},{"engine",engineName(tool.engine)},{"output",output}};
    const auto bytes=QJsonDocument(record).toJson();QSaveFile file(QDir(job).filePath("process.json"));
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())return "无法写入处理记录";
    return {};
}
QStringList productPaths(const Tool& tool,const QString& output,const QByteArray& reply){
    if(tool.id=="analyze")return {QDir(output).filePath("reference.tif")};
    const auto data=QJsonDocument::fromJson(reply).object();
    if(tool.id=="segment-plan")return {};
    if(tool.id=="disk-atlas")return {data["file"].toString()};
    if(tool.id=="segment-export")return data["segments"].toInt()==1?QStringList{data["first_file"].toString()}:QStringList{};
    if((tool.engine==Engine::Stack&&tool.command=="stack")||(tool.id=="extract-channel"&&data.contains("outputs"))){
        QStringList paths;for(const auto& item:data["outputs"].toArray())paths<<item.toObject()["file"].toString();
        return paths;
    }
    if(tool.id=="temporal")return {QDir(data["output"].toString()).filePath("stack_linear.fits")};
    if(tool.id=="animate" || tool.id=="as3")return {};
    return {output};
}
ContainerRun::ContainerRun(QWidget* parent):QObject(parent){
    connect(&process,&QProcess::started,this,[this]{if(cancelled)process.kill();});
    connect(&process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
        if(e==QProcess::FailedToStart)nextTarget(process.errorString());
    });
    connect(&process,&QProcess::finished,this,[this](int code,QProcess::ExitStatus status){
        const auto reply=process.readAllStandardOutput();const auto error=QString::fromUtf8(process.readAllStandardError()).trimmed();
        if(cancelled){finish(true);return;}
        if(code||status!=QProcess::NormalExit){nextTarget(error.isEmpty()?QString("处理引擎异常退出"):error);return;}
        const auto& stage=steps[stepIndex];
        const auto& tool=*stage.process.tool;
        if(stage.forwardRanking){
            const auto ranking=QDir(output).filePath("analysis.json");
            if(!QFileInfo(ranking).isFile()){nextTarget("分析程序未生成帧质量排名");return;}
            pending.push_back({input,stepIndex+1,ranking,channelSource});continueBranches();return;
        }
        auto paths=productPaths(tool,output,reply);
        const bool last=stepIndex+1==steps.size();
        if(!last&&tool.id=="segment-export"&&paths.isEmpty()){
            const auto count=QJsonDocument::fromJson(reply).object()["segments"].toInt();
            QFile manifest(QDir(output).filePath("segments.jsonl"));
            if(!manifest.open(QIODevice::ReadOnly)){nextTarget("无法读取分段清单");return;}
            while(!manifest.atEnd()){
                const auto file=QJsonDocument::fromJson(manifest.readLine()).object()["file"].toString();
                if(file.isEmpty()||QFileInfo(file).fileName()!=file){nextTarget("分段清单中的文件名无效");return;}
                paths<<QDir(output).filePath(file);
            }
            if(paths.size()!=count){nextTarget("分段清单和导出数量不一致");return;}
        }
        if(paths.isEmpty() && (!last || !QFileInfo::exists(output))){nextTarget("此步骤没有生成可传给下一步的素材");return;}
        for(const auto& path:paths)if(path.isEmpty()||!QFileInfo::exists(path)){nextTarget("找不到处理结果");return;}
        if(last)products.push_back({output,reply});
        else for(const auto& path:paths)pending.push_back({path,stepIndex+1,{},tool.id=="extract-channel"?path:channelSource});
        continueBranches();
    });
}
ContainerRun::~ContainerRun(){
    process.blockSignals(true);
    if(process.state()!=QProcess::NotRunning){process.kill();process.waitForFinished();}
}
void ContainerRun::start(QVector<JobTarget> inputs,QVector<ProcessStep> recipe,bool makeCopy,const QString& root){
    if(busy()||inputs.isEmpty()||recipe.isEmpty())return;
    targets=std::move(inputs);steps.clear();
    for(const auto& item:recipe)steps.append(workflowStages(item));
    copy=makeCopy;directory=root;
    targetIndex=0;stepIndex=0;errors=0;cancelled=false;input=channelSource=targets.front().path;nextStep();
}
void ContainerRun::nextStep(const QString& ranking){
    if(cancelled){finish(true);return;}
    auto step=steps[stepIndex].process;QString job;
    if(!ranking.isEmpty())step.values["ranking"]=ranking;
    if(step.tool->command=="stack")step.values["channel-source"]=channelSource;
    progress(QString("%1 / %2  ·  %3  ·  第 %4 / %5 步  %6").arg(targetIndex+1).arg(targets.size())
        .arg(QFileInfo(input).fileName()).arg(stepIndex+1).arg(steps.size()).arg(step.tool->name));
    const auto error=prepareJob(*step.tool,input,step.values,copy,directory,job,output);
    if(!error.isEmpty()){nextTarget(error);return;}
    process.setWorkingDirectory(job);
    process.start(QDir(QCoreApplication::applicationDirPath()).filePath(engineName(step.tool->engine)+".exe"),
                  argumentsFor(*step.tool,input,output,step.values));
}
void ContainerRun::continueBranches(){
    if(!pending.isEmpty()){
        const auto branch=pending.takeFirst();input=branch.path;channelSource=branch.channelSource;
        stepIndex=branch.step;nextStep(branch.ranking);return;
    }
    // Publish together after every branch succeeds. In-place mode gives the
    // first result to the target document and exposes the others as copies.
    for(int i=0;i<products.size();++i)
        publish(targets[targetIndex],*steps.back().process.tool,products[i].output,products[i].reply,copy||i!=0);
    nextTarget({});
}
void ContainerRun::nextTarget(const QString& failure){
    pending.clear();products.clear();
    if(cancelled){finish(true);return;}
    if(!failure.isEmpty()){
        ++errors;progress(QString("%1 · 第 %2 步 %3 失败：%4").arg(QFileInfo(targets[targetIndex].path).fileName())
            .arg(stepIndex+1).arg(steps[stepIndex].process.tool->name,failure));
    }
    if(++targetIndex==targets.size()){finish(false);return;}
    input=channelSource=targets[targetIndex].path;stepIndex=0;QTimer::singleShot(0,this,[this]{nextStep();});
}
void ContainerRun::finish(bool stopped){
    pending.clear();products.clear();targets.clear();steps.clear();finished(targetIndex-errors,errors,stopped);
}
void ContainerRun::cancel(){
    if(!busy())return;
    cancelled=true;if(process.state()!=QProcess::NotRunning)process.kill();
}
