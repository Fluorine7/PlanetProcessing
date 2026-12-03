#include "quality_ranking.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QtEndian>
#include <algorithm>
#include <bit>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace {
void require(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
QJsonObject object(const QByteArray& b){
    QJsonParseError error;
    auto doc=QJsonDocument::fromJson(b,&error);require(error.error==QJsonParseError::NoError&&doc.isObject(),"分析记录 JSON 格式无效");
    return doc.object();
}
void metadata(QualityRanking& r,const QJsonObject& o){
    r.source=o["source"].toString();r.width=o["width"].toInt();r.height=o["height"].toInt();
    r.sourceFrames=o["source_frames"].toInt();
    if(o.contains("source_stamp")){
        bool ok=false;r.stamp=o["source_stamp"].toString().toULongLong(&ok);
        require(ok&&r.stamp!=0,"分析记录的素材标识无效");
    }
    require(!r.source.isEmpty()&&r.width>0&&r.height>0&&r.sourceFrames>0,"分析记录缺少原素材信息");
}
void add(QualityRanking& r,const QJsonObject& row){
    require(row["valid"].isBool()&&row["index"].isDouble(),"分析记录中有无效帧条目");
    ++r.evaluated;
    if(row["valid"].toBool())r.ranked.push_back({row["index"].toInt(-1),float(row["quality"].toDouble(NAN))});
}
void binary(QFile& f,QualityRanking& r){
    require(f.readLine(40)=="PP-RANK-1\n","质量排名文件版本或标识无效");
    const auto meta=object(f.readLine(1024*1024));metadata(r,meta);
    r.evaluated=meta["evaluated"].toInt(-1);const int n=meta["valid"].toInt(-1);
    require(n>=0&&r.evaluated>=n&&r.evaluated<=r.sourceFrames&&f.size()-f.pos()==qint64(n)*8,"质量排名文件长度或帧数不符");
    r.ranked.reserve(n);
    while(!f.atEnd()){
        const auto bytes=f.read(65536);
        require(!bytes.isEmpty()&&bytes.size()%8==0,"读取质量排名失败");
        for(qsizetype j=0;j<bytes.size();j+=8){
            const auto* p=bytes.constData()+j;
            r.ranked.push_back({int(qFromLittleEndian<quint32>(p)),std::bit_cast<float>(qFromLittleEndian<quint32>(p+4))});
        }
    }
}
void json(QFile& f,QualityRanking& r){
    if(f.size()<16*1024*1024){
        const auto all=object(f.readAll());metadata(r,all);
        require(all["frames"].isArray(),"分析记录缺少帧列表");
        for(const auto row:all["frames"].toArray())add(r,row.toObject());
        return;
    }
    // Existing native reports write each frame on its own line. Keep large
    // historical reports out of the UI thread and avoid a full JSON DOM.
    QByteArray header;
    while(!f.atEnd()){
        auto line=f.readLine(8*1024*1024);
        const auto marker=line.indexOf("\"frames\":[");
        if(marker>=0){header+=line.left(marker)+"\"frames\":[]}";break;}
        header+=line;require(header.size()<16*1024*1024,"分析头过大，请使用同目录的 .pprank");
    }
    metadata(r,object(header));
    while(!f.atEnd()){
        auto line=f.readLine(65536).trimmed();
        if(line.startsWith(']'))return;
        if(line.endsWith(','))line.chop(1);
        add(r,object(line));
    }
    throw std::runtime_error("分析记录的帧列表被截断");
}
QualityRanking loadRankingFile(const QString& path){
    QualityRanking r;
    try{
        r.path=path;
        QFile f(r.path);require(f.open(QIODevice::ReadOnly),"无法打开质量分析记录");
        if(r.path.endsWith(".pprank",Qt::CaseInsensitive))binary(f,r);else json(f,r);
        require(r.evaluated<=r.sourceFrames&&!r.ranked.isEmpty(),"分析记录没有可用帧");
        for(const auto& p:r.ranked)require(p.frame>=0&&p.frame<r.sourceFrames&&std::isfinite(p.value),"排名包含越界帧号或无效质量值");
        require(std::is_sorted(r.ranked.cbegin(),r.ranked.cend(),[](const auto& a,const auto& b){return a.value>b.value;}),"质量排名中的分数顺序无效");
        r.chronological.resize(r.ranked.size());std::iota(r.chronological.begin(),r.chronological.end(),0);
        std::sort(r.chronological.begin(),r.chronological.end(),[&](int a,int b){return r.ranked[a].frame<r.ranked[b].frame;});
        for(qsizetype i=1;i<r.chronological.size();++i)
            require(r.ranked[r.chronological[i-1]].frame!=r.ranked[r.chronological[i]].frame,"排名中出现了重复帧号");
    }catch(const std::exception& e){r.error=QString::fromUtf8(e.what());}
    return r;
}
}

QualityRanking readQualityRanking(const QString& path){
    const QFileInfo report(path);
    if(report.suffix().compare("json",Qt::CaseInsensitive)==0){
        const QFileInfo side(report.dir().filePath(report.completeBaseName()+".pprank"));
        if(side.isFile()&&side.lastModified()>=report.lastModified()){
            auto cached=loadRankingFile(side.absoluteFilePath());
            if(cached.error.isEmpty())return cached;
        }
    }
    return loadRankingFile(report.absoluteFilePath());
}
