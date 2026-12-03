#include "segment_plan.h"
#include <QDataStream>
#include <QDateTime>
#include <QTimeZone>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <cmath>
#include <stdexcept>

namespace {
void ensure(bool ok,const char* message){if(!ok)throw std::runtime_error(message);}
}
QString segmentTime(quint64 ticks,bool utc){
    if(!utc)return QString::number(double(ticks)/10000000.,'f',3)+" s";
    const qint64 milliseconds=qint64(ticks/10000)-62135596800000LL;
    return QDateTime::fromMSecsSinceEpoch(milliseconds,QTimeZone::utc()).toString("yyyy-MM-dd HH:mm:ss")+
        QString(".%1").arg(ticks%10000000,7,10,QChar('0'));
}
void writeSegmentPlan(const QString& path,const SegmentPlan& p){
    ensure(!QFileInfo::exists(path)&&!p.rows.isEmpty(),"分段表已存在或没有片段");
    QSaveFile file(path);ensure(file.open(QIODevice::WriteOnly),"无法写入分段表");
    QJsonObject meta{{"source",p.source},{"source_stamp",QString::number(p.stamp)},{"source_frames",qint64(p.sourceFrames)},
        {"first",qint64(p.first)},{"last",qint64(p.last)},{"utc",p.utc},{"seconds",p.seconds},{"fps",p.fps},{"segments",p.rows.size()},
        {"split_on_reset",p.splitOnReset},{"clock_resets",p.clockResets}};
    const auto header="PP-SEGMENTS-1\n"+QJsonDocument(meta).toJson(QJsonDocument::Compact)+'\n';
    ensure(file.write(header)==header.size(),"分段表头写入失败");
    QDataStream stream(&file);stream.setByteOrder(QDataStream::LittleEndian);
    for(const auto& row:p.rows)stream<<row.first<<row.last<<row.begin<<row.middle<<row.end;
    ensure(stream.status()==QDataStream::Ok&&file.commit(),"分段表保存失败");
}
SegmentPlan readSegmentPlan(const QString& path){
    SegmentPlan p;p.path=QFileInfo(path).absoluteFilePath();
    try{
        QFile f(path);ensure(f.open(QIODevice::ReadOnly),"无法读取分段表");
        ensure(f.readLine(64)=="PP-SEGMENTS-1\n","无法识别分段表版本");
        const auto meta=QJsonDocument::fromJson(f.readLine(1024*1024)).object();
        p.source=meta["source"].toString();p.stamp=meta["source_stamp"].toString().toULongLong();
        const auto count=meta["source_frames"].toInteger(-1),first=meta["first"].toInteger(-1),last=meta["last"].toInteger(-1);
        const int size=meta["segments"].toInt(-1);
        ensure(!p.source.isEmpty()&&p.stamp&&count>0&&count<=UINT32_MAX&&first>=0&&last>=first&&last<count&&
            size>0&&size<=last-first+1&&f.size()-f.pos()==qint64(size)*32,"分段表记录长度或原片范围有误");
        p.sourceFrames=quint32(count);p.first=quint32(first);p.last=quint32(last);
        p.utc=meta["utc"].toBool();p.seconds=meta["seconds"].toDouble();p.fps=meta["fps"].toDouble();
        p.splitOnReset=meta["split_on_reset"].toBool();
        ensure(p.seconds>0&&(p.utc||p.fps>0),"分段表缺少时间基准");
        p.rows.reserve(size);QDataStream stream(&f);stream.setByteOrder(QDataStream::LittleEndian);
        quint64 next=p.first,previous=0;
        for(int i=0;i<size;++i){
            CaptureSegment row;stream>>row.first>>row.last>>row.begin>>row.middle>>row.end;
            if(row.begin<previous)++p.clockResets;
            ensure(stream.status()==QDataStream::Ok&&row.first==next&&row.last>=row.first&&row.last<=p.last&&
                (p.splitOnReset||row.begin>=previous)&&row.begin<=row.middle&&row.middle<=row.end,"分段表中有不连续的帧号或段内逆序时间");
            p.rows.push_back(row);next=quint64(row.last)+1;previous=row.end;
        }
        ensure(next==quint64(p.last)+1,"分段表未覆盖记录范围");
        ensure(p.clockResets==meta["clock_resets"].toInt(),"分段表中的时钟回退记录不一致");
    }catch(const std::exception& e){p.error=QString::fromUtf8(e.what());p.rows.clear();}
    return p;
}
