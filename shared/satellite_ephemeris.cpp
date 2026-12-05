#include "observing_internal.h"
#include <QBuffer>
#include <QDataStream>
#include <QMap>
#include <array>
#include <mutex>
#include <optional>

extern "C" int pp_libastro_moon(const char*,double,double*,double*,double*,int*,int*);

namespace pp::observing {
QByteArray observingResource(const char*);
using namespace internal;
namespace {
struct MoonModel {const char* name;double radius;};
const QMap<QString,QVector<MoonModel>> models{
    {"Mars",{{"Phobos",11.1},{"Deimos",6.2}}},
    {"Jupiter",{{"Io",1821.6},{"Europa",1560.8},{"Ganymede",2634.1},{"Callisto",2410.3}}},
    {"Saturn",{{"Mimas",198.2},{"Enceladus",252.1},{"Tethys",531.1},{"Dione",561.4},
               {"Rhea",763.8},{"Titan",2574.7},{"Hyperion",135},{"Iapetus",734.5}}},
    {"Uranus",{{"Miranda",235.8},{"Ariel",578.9},{"Umbriel",584.7},{"Titania",788.9},{"Oberon",761.4}}},
    {"Neptune",{{"Triton",1353.4}}}};

std::optional<Vec> triton(double jd){
    struct Table {double start=0,step=0;QVector<std::pair<Vec,Vec>> states;};
    static const auto table=[]{
        const auto bytes=observingResource("triton.bin");
        QDataStream stream(bytes);stream.setByteOrder(QDataStream::LittleEndian);
        Table data;quint32 size=0;
        stream>>data.start>>data.step>>size;
        if(data.step<=0||size<2||bytes.size()!=20+24*qint64(size))
            throw std::runtime_error("海卫一轨道表损坏");
        stream.setFloatingPointPrecision(QDataStream::SinglePrecision);
        for(quint32 i=0;i<size;++i){
            std::array<float,6> s{};
            for(auto& n:s)stream>>n;
            data.states.append({{s[0],s[1],s[2]},{s[3],s[4],s[5]}});
        }
        return data;
    }();
    const double index=(jd-table.start)/table.step;
    if(index<0||index>=table.states.size()-1)return {};
    const int i=int(index);
    auto propagate=[&](int j){
        const auto [r,v]=table.states[j];
        const auto normal=r.cross(v).unit();
        const auto angle=(jd-table.start-j*table.step)*2*std::acos(-1.)/5.876854;
        return r*std::cos(angle)+normal.cross(r)*std::sin(angle);
    };
    const double f=index-i;
    return propagate(i)*(1-f)+propagate(i+1)*f;
}
}

QStringList satelliteBodies(){return {"Mars","Jupiter","Saturn","Uranus","Neptune"};}

QVector<Satellite> satellites(const QString& body,const QDateTime& utc,Site site){
    if(!models.contains(body))return {};
    const auto v=view(body,utc,site,true);
    const auto& d=v.disk;
    const Vec pole{0,std::cos(d.latitude*DEG2RAD),std::sin(d.latitude*DEG2RAD)};
    const auto metric=[&](Vec p){return p+pole*((1/(d.polarRatio*d.polarRatio)-1)*pole.dot(p));};
    const auto basis=[&](Vec p){return Vec{v.east.dot(p),v.north.dot(p),v.front.dot(p)};};
    const auto sun=basis(v.sun);
    const double a=sun.dot(metric(sun));
    const double angle=d.poleAngle*DEG2RAD;
    QVector<Satellite> result;
    std::array<astro_state_vector_t,4> jovian{};
    if(body=="Jupiter"){
        const auto j=Astronomy_JupiterMoons(v.emission);
        jovian={j.io,j.europa,j.ganymede,j.callisto};
    }
    int i=0;
    for(const auto model:models[body]){
        Vec p;
        int visible=1,lit=1;
        if(body=="Jupiter"){
            const auto s=jovian[i++];
            if(s.status!=ASTRO_SUCCESS)throw std::runtime_error("木星卫星星历计算失败");
            Vec pos{s.x,s.y,s.z};
            pos=pos+Vec{s.vx,s.vy,s.vz}*(v.front.dot(pos)/C_AUDAY);
            p=basis(pos)*(KM_PER_AU/v.radius*d.distance/(d.distance-v.front.dot(pos)));
        }else if(body=="Neptune"){
            const auto pos=triton(2451545.+v.emission.tt);
            if(!pos)throw std::runtime_error("海卫一轨道表仅覆盖 1900–2101 年");
            p=basis(*pos)*(1/v.radius);
        }else{
            double x=0,y=0,z=0;
            static std::mutex guard;
            const std::lock_guard lock(guard);
            if(!pp_libastro_moon(model.name,2451545.+time(utc).ut,&x,&y,&z,&visible,&lit))
                throw std::runtime_error("卫星轨道计算失败");
            // libastro supplies apparent east, south, and observer-facing coordinates.
            p={-x*std::cos(angle)-y*std::sin(angle),x*std::sin(angle)-y*std::cos(angle),z};
        }
        const double b=p.dot(metric(sun)), discr=b*b-a*(p.dot(metric(p))-1);
        const double limb=std::hypot(p.x,p.y/d.aspect);
        Satellite moon{model.name,p.x,p.y,p.z,model.radius/v.radius,
                       visible&&!(p.z<0&&limb<1),lit!=0};
        if(body=="Jupiter"||body=="Neptune")moon.illuminated=!(b<0&&discr>=0);
        if(discr>=0){
            const double distance=(b-std::sqrt(discr))/a;
            const auto shadow=p-sun*distance;
            moon.hasShadow=distance>0&&metric(shadow).z>0;
            if(moon.hasShadow)moon.shadow={shadow.x,shadow.y};
        }
        result.append(moon);
    }
    return result;
}
}
