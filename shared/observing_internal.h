#pragma once
#include "observing.h"
#include "astronomy.h"
#include <cmath>
#include <stdexcept>

namespace pp::observing::internal {
struct Vec {
    double x=0, y=0, z=0;
    Vec operator+(Vec b) const {return {x+b.x,y+b.y,z+b.z};}
    Vec operator-(Vec b) const {return {x-b.x,y-b.y,z-b.z};}
    Vec operator*(double s) const {return {x*s,y*s,z*s};}
    double dot(Vec b) const {return x*b.x+y*b.y+z*b.z;}
    Vec cross(Vec b) const {return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    double norm() const {return std::sqrt(dot(*this));}
    Vec unit() const {return *this*(1/norm());}
};
inline Vec vector(astro_vector_t v) {
    if(v.status!=ASTRO_SUCCESS)throw std::runtime_error("天体位置计算失败");
    return {v.x,v.y,v.z};
}
inline astro_time_t time(const QDateTime& utc) {
    if(!utc.isValid())throw std::runtime_error("需要有效的观测 UTC");
    return Astronomy_TimeFromDays(double(utc.toMSecsSinceEpoch()-946728000000LL)/86400000.);
}
inline QDateTime date(astro_time_t t) {
    return QDateTime::fromMSecsSinceEpoch(946728000000LL+qRound64(t.ut*86400000.),Qt::UTC);
}
inline astro_observer_t observer(Site s) {
    if(!std::isfinite(s.latitude)||!std::isfinite(s.longitude)||!std::isfinite(s.height)||
       std::abs(s.longitude)>180||std::abs(s.latitude)>90||s.height< -500||s.height>10000)
        throw std::runtime_error("观测站坐标或海拔超出范围");
    return Astronomy_MakeObserver(s.latitude,s.longitude,s.height);
}
inline double wrap(double angle) {return angle-360*std::floor(angle/360);}
struct View {
    Disk disk;
    Vec front, east, north, sun;
    astro_time_t emission;
    double radius;
};
View view(const QString&,const QDateTime&,Site,bool geocentric=false);
}
