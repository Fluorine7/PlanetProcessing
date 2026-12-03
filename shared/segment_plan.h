#pragma once
#include <QString>
#include <QVector>

struct CaptureSegment {
    quint32 first=0,last=0;
    quint64 begin=0,middle=0,end=0;
};
struct SegmentPlan {
    QString source,path,error;
    quint64 stamp=0;
    quint32 sourceFrames=0,first=0,last=0;
    bool utc=false;
    bool splitOnReset=false;
    int clockResets=0;
    double seconds=0,fps=0;
    QVector<CaptureSegment> rows;
};
void writeSegmentPlan(const QString& path,const SegmentPlan& plan);
SegmentPlan readSegmentPlan(const QString& path);
QString segmentTime(quint64 ticks,bool utc);
