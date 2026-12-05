#include "observing_internal.h"
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>

static void initObservingData(){Q_INIT_RESOURCE(observing);}

namespace pp::observing {
using namespace internal;
namespace {
struct Body { const char* id; const char* label; double radius, polar; };
const Body bodyTable[]{
    {"Sun","太阳",695700,695700},{"Moon","月球",1738.1,1736},
    {"Mercury","水星",2439.7,2439.7},{"Venus","金星",6051.8,6051.8},
    {"Mars","火星",3396.19,3376.2},{"Jupiter","木星",71492,66854},
    {"Saturn","土星",60268,54364},{"Uranus","天王星",25559,24973},
    {"Neptune","海王星",24764,24341},{"Pluto","冥王星",1188.3,1188.3}};

QByteArray resource(const char* name) {
    static const bool ready=[] {initObservingData();return true;}();
    Q_UNUSED(ready)
    QFile file(QString(":/observing/")+name);
    if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("观测数据资源无法读取");
    return file.readAll();
}

const QHash<QString,QVector<Feature>>& iau() {
    static const auto data=[] {
        QHash<QString,QVector<Feature>> out;
        const auto lines=resource("iau-features.tsv").split('\n');
        for(qsizetype i=1;i<lines.size();++i){
            const auto cells=QString::fromUtf8(lines[i]).trimmed().split('\t');
            if(cells.size()!=7)continue;
            bool eastOk=false,northOk=false;
            const double east=cells[3].toDouble(&eastOk), north=cells[4].toDouble(&northOk);
            if(eastOk&&northOk&&std::abs(north)<=90)
                out[cells[0]].append({cells[1],cells[2],"IAU / USGS #"+cells[6],{},east,north,cells[5].toDouble(),true});
        }
        return out;
    }();
    return data;
}

const QJsonArray& meridian() {
    static const auto data=QJsonDocument::fromJson(resource("surface_catalog.json")).object()["features"].toArray();
    return data;
}
}

QByteArray observingResource(const char* name){return resource(name);}

QStringList bodies(){
    QStringList ids;
    for(const auto& b:bodyTable)ids<<b.id;
    return ids;
}

QString bodyLabel(const QString& id){
    for(const auto& b:bodyTable)if(id==b.id)return QString::fromUtf8(b.label);
    return id;
}

double bodyPolarRatio(const QString& id){
    for(const auto& b:bodyTable)if(id==b.id)return b.polar/b.radius;
    throw std::runtime_error("此天体没有盘面尺寸");
}

QStringList featureBodies(){
    auto ids=bodies();
    auto extra=iau().keys();extra.sort(Qt::CaseInsensitive);
    for(const auto& id:extra)if(!ids.contains(id))ids<<id;
    return ids;
}

View internal::view(const QString& id,const QDateTime& utc,Site site,bool geocentric) {
    const auto* b=std::find_if(std::begin(bodyTable),std::end(bodyTable),[&](const auto& row){return id==row.id;});
    if(b==std::end(bodyTable))throw std::runtime_error("此天体没有盘面星历");
    auto t=time(utc);
    const auto target=Astronomy_BodyCode(b->id);
    const auto place=observer(site);
    const auto eq=Astronomy_Equator(target,&t,place,EQUATOR_OF_DATE,ABERRATION);
    if(eq.status!=ASTRO_SUCCESS)throw std::runtime_error("站心星历计算失败");
    const auto horizon=Astronomy_Horizon(&t,place,eq.ra,eq.dec,REFRACTION_NORMAL);
    const auto geo=vector(Astronomy_GeoVector(target,t,NO_ABERRATION));
    const auto line=geocentric?geo:geo-vector(Astronomy_ObserverVector(&t,place,EQUATOR_J2000));
    auto emission=Astronomy_AddDays(t,-line.norm()/C_AUDAY);
    const auto axis=Astronomy_RotationAxis(target,&emission);
    const Vec pole=vector(axis.north), look=line.unit(), front=look*(-1);
    const Vec skyEast=Vec{0,0,1}.cross(look).unit(), skyNorth=look.cross(skyEast);
    const Vec diskNorth=(pole-front*pole.dot(front)).unit(), diskEast=diskNorth.cross(front);
    const auto ra=axis.ra*HOUR2RAD;
    const Vec node{-std::sin(ra),std::cos(ra),0};
    const auto bearing=std::atan2(front.dot(pole.cross(node)),front.dot(node))*RAD2DEG;
    Disk d;
    d.ra=eq.ra;d.dec=eq.dec;d.altitude=horizon.altitude;d.azimuth=horizon.azimuth;
    d.distance=line.norm();d.diameter=7200*std::asin(b->radius/(d.distance*KM_PER_AU))*RAD2DEG;
    d.poleAngle=std::atan2(pole.dot(skyEast),pole.dot(skyNorth))*RAD2DEG;
    d.latitude=std::asin(std::clamp(pole.dot(front),-1.,1.))*RAD2DEG;
    d.west=wrap(axis.spin-bearing);
    d.systemI=d.systemII=d.west;
    if(id=="Jupiter"){
        d.systemI=wrap(67.1+877.90003539*emission.tt-bearing);
        d.systemII=wrap(43.3+870.27003539*emission.tt-bearing);
    }else if(id=="Saturn"){
        d.systemI=wrap(227.2037+844.3*emission.tt-bearing);
        d.systemII=wrap(105.4857+812.*emission.tt-bearing);
    }
    d.polarRatio=b->polar/b->radius;
    d.aspect=std::hypot(std::sin(d.latitude*DEG2RAD),d.polarRatio*std::cos(d.latitude*DEG2RAD));
    Vec sun=front;
    if(target!=BODY_SUN){
        const auto sunward=vector(Astronomy_HelioVector(target,emission))*(-1);
        sun=sunward.unit();
        d.phase=std::acos(std::clamp(sun.dot(front),-1.,1.))*RAD2DEG;
        d.light=(1+sun.dot(front))/2;
        d.sunAngle=std::atan2(sun.dot(skyEast),sun.dot(skyNorth))*RAD2DEG;
        d.solarHalfAngle=std::asin(695700/(sunward.norm()*KM_PER_AU))*RAD2DEG;
    }
    if(target==BODY_MOON){
        const auto lib=Astronomy_Libration(t);
        d.librationEast=lib.elon;d.librationNorth=lib.elat;
    }
    return {d,front,diskEast,diskNorth,sun,emission,b->radius};
}

Disk disk(const QString& body,const QDateTime& utc,Site site){return view(body,utc,site).disk;}

QVector<Feature> features(const QString& body,const QDateTime& utc){
    auto rows=iau().value(body);
    for(const auto& value:meridian()){
        const auto item=value.toObject();
        if(item["body"].toString()!=body)continue;
        const auto start=QDateTime::fromString(item["valid_from"].toString(),Qt::ISODate);
        const auto end=QDateTime::fromString(item["valid_to"].toString(),Qt::ISODate);
        if((start.isValid()&&utc<start)||(end.isValid()&&utc>end))continue;
        const auto geometry=item["geometry"].toString();
        Feature f{item["name"].toString(),geometry,item["source"].toString(),item["system"].toString()};
        f.planetographic=true;f.latitude=item["latitude"].toDouble();
        if(geometry=="parallel"){
            for(int lon=0;lon<=360;lon+=3)f.outline.append({double(lon),f.latitude});
        }else if(geometry=="polygon"||geometry=="track_polygon"){
            double shift=0;
            if(geometry=="track_polygon"){
                const auto updates=item["positions"].toArray();
                const auto latest=updates.last().toArray();
                const auto last=QDateTime::fromString(latest[0].toString(),Qt::ISODate);
                if(!last.isValid())continue;
                shift=latest[1].toDouble()+last.secsTo(utc)/86400.*item["drift_deg_day"].toDouble();
                f.east=-shift;f.latitude=-22;f.positioned=true;
            }
            const auto points=item["points"].toArray();
            for(const auto& point:points){
                auto p=point.toArray();
                if(p.size()==2)f.outline.append({-p[0].toDouble()-shift,p[1].toDouble()});
            }
            if(f.outline.isEmpty())continue;
            f.outline.append(f.outline.first());
        }else if(item["longitude"].isDouble()){
            f.east=-item["longitude"].toDouble();f.positioned=true;
        }else continue;
        rows.append(f);
    }
    return rows;
}

QVector<Feature> solarRegions(const QByteArray& bulletin){
    // NOAA SRS Section I lists Carrington longitude (Lo) and heliographic latitude.
    static const QRegularExpression row(R"(^\s*(\d{4,5})\s+([NS])(\d{2})[EW]\d{2}\s+(\d{1,3})\s+\d+\s+)");
    QVector<Feature> out;
    bool section=false;
    for(const auto& line:QString::fromUtf8(bulletin).split('\n')){
        const auto s=line.trimmed();
        if(s.startsWith("I.")&&s.contains("Regions",Qt::CaseInsensitive)){section=true;continue;}
        if(s.startsWith("IA.")||s.startsWith("II."))break;
        if(!section)continue;
        const auto match=row.match(s);
        if(!match.hasMatch())continue;
        const double lat=match.captured(2)=="S"?-match.captured(3).toDouble():match.captured(3).toDouble();
        const double west=match.captured(4).toDouble();
        if(west<=360&&std::abs(lat)<=90)out.append({"NOAA "+match.captured(1),"太阳活动区","NOAA SRS","Carrington",-west,lat,0,true,true});
    }
    return out;
}

QPointF project(const Feature& f,const Disk& d,bool* visible){
    const double q=d.polarRatio;
    const double lat=f.latitude*DEG2RAD;
    const double reduced=f.planetographic?std::atan2(q*std::sin(lat),std::cos(lat)):
                                            std::atan2(std::sin(lat),q*std::cos(lat));
    const double west=f.system=="I"?d.systemI:f.system=="II"?d.systemII:d.west;
    // Positive body-fixed east is image-right in the north-up, unmirrored
    // tangent frame used for both surface features and satellite positions.
    const double delta=(f.east+west)*DEG2RAD;
    const double b=std::atan2(std::sin(d.latitude*DEG2RAD),q*std::cos(d.latitude*DEG2RAD));
    const double h=std::cos(reduced)*std::cos(delta), height=std::sin(reduced);
    if(visible)*visible=height*std::sin(b)+h*std::cos(b)>0;
    return {std::cos(reduced)*std::sin(delta),d.aspect*(height*std::cos(b)-h*std::sin(b))};
}
}
