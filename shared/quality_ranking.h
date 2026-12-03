#pragma once
#include <QString>
#include <QVector>

struct QualityPoint {int frame;float value;};
struct QualityRanking {
    QString source,path;
    quint64 stamp=0;
    int sourceFrames=0,width=0,height=0,evaluated=0;
    QVector<QualityPoint> ranked;
    QVector<int> chronological;
    QString error;
};
QualityRanking readQualityRanking(const QString& path);
