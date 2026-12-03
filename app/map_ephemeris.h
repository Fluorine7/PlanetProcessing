#pragma once
#include <QString>
#include <QVector>

class MapEphemeris {
public:
    MapEphemeris(const QString& csv,const QString& system);
    double meridian(quint64 utc,double maxGapSeconds) const;
    QString body,system;
private:
    struct Row {quint64 utc;double degrees;};
    QVector<Row> rows;
};
