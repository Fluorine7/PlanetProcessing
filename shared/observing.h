#pragma once
#include <QDateTime>
#include <QPointF>
#include <QStringList>
#include <QVector>
#include <functional>

namespace pp::observing {
struct Site { double longitude=0, latitude=0, height=0; };
struct Disk {
    double ra=0, dec=0, altitude=0, azimuth=0, distance=0;
    double diameter=0, poleAngle=0, latitude=0, west=0, systemI=0, systemII=0;
    double phase=0, light=1, sunAngle=0, solarHalfAngle=0, polarRatio=1, aspect=1;
    double librationEast=0, librationNorth=0;
};
struct Feature {
    QString name, type, source, system;
    double east=0, latitude=0, diameter=0;
    bool positioned=false, planetographic=false;
    QVector<QPointF> outline;
};
struct Satellite {
    QString name;
    double x=0, y=0, front=0, radius=0;
    bool visible=true, illuminated=true;
    bool hasShadow=false;
    QPointF shadow;
};
struct Event {
    QDateTime start, peak, end;
    QString target, kind, details;
};
enum class Plan { Horizon, Twilight, MoonPhases, EclipsesAndTransits, SatelliteEvents };
using Progress = std::function<bool(int,int)>;

QStringList bodies();
QString bodyLabel(const QString& id);
double bodyPolarRatio(const QString& id);
QStringList featureBodies();
QStringList satelliteBodies();
Disk disk(const QString&,const QDateTime&,Site={});
QVector<Feature> features(const QString&,const QDateTime&);
QVector<Feature> solarRegions(const QByteArray&);
QPointF project(const Feature&,const Disk&,bool* visible=nullptr);
QVector<Satellite> satellites(const QString&,const QDateTime&,Site={});
QVector<Event> plan(Plan,const QString&,const QDateTime&,const QDateTime&,Site={},Progress={});
}
