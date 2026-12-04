#include "segment_recording.h"
#include "work_progress.h"
#include "segment_plan.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <numeric>

namespace {
quint32 integer(const Params& p,const QString& key,int fallback,quint32 low,quint32 high){
    const double v=number(p,key,fallback,low,high);
    if(v!=std::floor(v))throw std::runtime_error("帧号和片段号必须为整数");
    return quint32(v);
}
SegmentPlan makePlan(const sms::SerReader& reader,const Params& params){
    SegmentPlan plan;plan.source=QFileInfo(QString::fromStdWString(reader.info.source.wstring())).absoluteFilePath();
    plan.sourceFrames=reader.info.frames;plan.stamp=reader.info.sourceStamp;
    plan.first=integer(params,"first",0,0,plan.sourceFrames-1);
    plan.last=params.value("last","-1")=="-1"?plan.sourceFrames-1:integer(params,"last",0,plan.first,plan.sourceFrames-1);
    plan.seconds=number(params,"seconds",90,.01,86400);
    plan.fps=number(params,"fps",0,0,1000000);
    plan.utc=plan.fps==0;
    const auto reset=params.value("clock-reset","回退时另起片段");
    if(reset!="回退时另起片段"&&reset!="回退时报错")throw std::runtime_error("未知的时钟回退处理方式");
    plan.splitOnReset=plan.utc&&reset=="回退时另起片段";
    if(plan.utc&&!reader.info.hasTimestamps)throw std::runtime_error("原录像没有逐帧 UTC，请填写实测帧率");
    if(!plan.utc&&plan.fps<.01)throw std::runtime_error("手工帧率须至少为 0.01 fps");
    const auto duration=quint64(std::llround(plan.seconds*10000000.));
    auto tick=[&](quint32 i)->quint64{
        if(!plan.utc)return quint64(std::llround(double(i-plan.first)*10000000./plan.fps));
        const auto value=reader.timestamp(i);
        if(value==0||value>3155378975999999999ULL)throw std::runtime_error(QString("原片第 %1 帧的 UTC 无效").arg(quint64(i)+1).toStdString());
        return value;
    };
    quint32 first=plan.first;quint64 start=tick(first),previous=start;bool advanced=false;
    const quint64 frames=quint64(plan.last)-plan.first+1;
    pp::workProgress("检查逐帧时间并划分片段",0,frames);
    auto append=[&](quint32 last){plan.rows.push_back({first,last,start,tick(first+(last-first)/2),previous});};
    for(quint64 n=quint64(first)+1;n<=plan.last;++n){
        const quint32 i=quint32(n);const auto t=tick(i);
        if(t<previous){
            if(!plan.splitOnReset)throw std::runtime_error(QString("原片第 %1 帧的 UTC 早于上一帧，请检查时钟回退设置").arg(n+1).toStdString());
            ++plan.clockResets;append(i-1);first=i;start=t;
        }else if(t-start>=duration){append(i-1);first=i;start=t;}
        advanced|=t>previous;
        previous=t;
        const auto done=n-plan.first+1;
        if(pp::progressSample(done,frames))pp::workProgress("检查逐帧时间并划分片段",done,frames);
    }
    if(plan.last>plan.first&&!advanced)throw std::runtime_error("所选帧没有向前递增的时间，请指定帧率");
    append(plan.last);
    if(frames==1)pp::workProgress("检查逐帧时间并划分片段",1,1);
    return plan;
}
QJsonObject exportSegments(const sms::SerReader& reader,const QString& output,const Params& params){
    const auto plan=readSegmentPlan(params.value("plan"));
    if(!plan.error.isEmpty())throw std::runtime_error(plan.error.toStdString());
    if(reader.info.sourceStamp!=plan.stamp||reader.info.frames!=plan.sourceFrames||
       QFileInfo(plan.source)!=QFileInfo(QString::fromStdWString(reader.info.source.wstring())))
        throw std::runtime_error("分段表与原录像不匹配，请重新生成分段表");
    const auto first=integer(params,"segment-first",1,1,quint32(plan.rows.size()))-1;
    const auto last=params.value("segment-last","0")=="0"?quint32(plan.rows.size())-1:
        integer(params,"segment-last",1,first+1,quint32(plan.rows.size()))-1;
    const quint64 total=quint64(plan.rows[last].last)-plan.rows[first].first+1;
    const auto target=QFileInfo(output).absoluteFilePath(),parent=QFileInfo(target).absolutePath();
    if(QFileInfo::exists(target)||!QDir().mkpath(parent))throw std::runtime_error("请选择一个新的分段输出目录");
    const quint64 frameCost=reader.info.frameBytes+(reader.info.hasTimestamps?8:0);
    const quint64 required=total*frameCost+quint64(last-first+1)*178;
    const auto available=QStorageInfo(parent).bytesAvailable();
    if(available>=0&&quint64(available)<required)throw std::runtime_error("磁盘剩余空间不足，请缩小片段范围");
    QTemporaryDir stage(QDir(parent).filePath(".pp-segments-XXXXXX"));
    if(!stage.isValid())throw std::runtime_error("无法创建分段输出目录");
    QFile manifest(stage.filePath("segments.jsonl"));
    if(!manifest.open(QIODevice::WriteOnly))throw std::runtime_error("无法写入分段清单");
    QString firstFile;
    for(quint32 i=first;i<=last;++i){
        const auto& segment=plan.rows[i];
        const auto filename=QString("%1_f%2-%3.ser").arg(i+1,4,10,QChar('0')).arg(quint64(segment.first)+1).arg(quint64(segment.last)+1);
        std::vector<uint32_t> frames(size_t(segment.last-segment.first)+1);
        std::iota(frames.begin(),frames.end(),segment.first);
        const auto phase="导出片段 "+std::to_string(i-first+1)+"/"+std::to_string(last-first+1);
        reader.exportSer(stage.filePath(filename).toStdWString(),frames,nullptr,true,[&](size_t done,size_t total){
            pp::workProgress(phase,done,total);
        });
        if(i==first)firstFile=QDir(target).filePath(filename);
        QJsonObject item{{"file",filename},{"source",plan.source},{"source_stamp",QString::number(plan.stamp)},
                {"segment",qint64(i)+1},{"first_zero_based",qint64(segment.first)},{"last_zero_based",qint64(segment.last)},
                {"time_basis",plan.utc?"SER UTC":"manual fps"},{"start",segmentTime(segment.begin,plan.utc)},{"end",segmentTime(segment.end,plan.utc)}};
        const auto line=QJsonDocument(item).toJson(QJsonDocument::Compact)+'\n';
        if(manifest.write(line)!=line.size())throw std::runtime_error("写入分段清单失败");
    }
    pp::workProgress("写入分段清单");
    if(!manifest.flush())throw std::runtime_error("分段清单写入失败");manifest.close();
    if(!QDir().rename(stage.path(),target))throw std::runtime_error("无法发布分段目录");
    stage.setAutoRemove(false);
    return {{"directory",target},{"first_file",firstFile},{"segments",qint64(last-first)+1},{"frames",qint64(total)}};
}
}
QJsonObject segmentRecording(const QString& op,const QString& source,const QString& output,const Params& params){
    if(QFileInfo(source).suffix().compare("ser",Qt::CaseInsensitive)!=0||!QFileInfo(source).isFile())
        throw std::runtime_error("分段处理需要原始 SER 录像");
    sms::SerReader reader(source.toStdWString());
    if(op=="segment-export")return exportSegments(reader,output,params);
    const auto plan=makePlan(reader,params);writeSegmentPlan(output,plan);
    return {{"file",output},{"segments",plan.rows.size()},{"source_frames",qint64(plan.sourceFrames)},{"time_basis",plan.utc?"SER UTC":"manual fps"},{"clock_resets",plan.clockResets}};
}
