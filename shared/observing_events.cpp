#include "observing_internal.h"
#include <QMap>
#include <QSet>
#include <algorithm>

namespace pp::observing {
using namespace internal;
namespace {
QString eclipseName(astro_eclipse_kind_t type){
    switch(type){
    case ECLIPSE_TOTAL:return "全食";
    case ECLIPSE_ANNULAR:return "环食";
    case ECLIPSE_PARTIAL:return "偏食";
    default:return "半影食";
    }
}
QString percentage(double n){return QString("%1%").arg(n*100,0,'f',1);}
void report(const Progress& update,int done,int total){
    if(update&&!update(done,total))throw std::runtime_error("已停止");
}
double horizon(astro_body_t body,astro_time_t t,astro_observer_t site){
    const auto at=Astronomy_Equator(body,&t,site,EQUATOR_OF_DATE,ABERRATION);
    if(at.status!=ASTRO_SUCCESS)throw std::runtime_error("天体高度计算失败");
    return Astronomy_Horizon(&t,site,at.ra,at.dec,REFRACTION_NORMAL).altitude;
}

using State=QPair<QString,QString>;
QSet<State> moonStates(const QString& body,const QDateTime& now,Site site){
    const auto v=view(body,now,site,true);
    const auto& d=v.disk;
    const Vec sun{v.sun.dot(v.east),v.sun.dot(v.north),v.sun.dot(v.front)};
    const auto moons=satellites(body,now,site);
    QSet<State> present;
    auto emitState=[&](const QString& name,const QString& event,bool active){
        if(active)present.insert({name,event});
    };
    for(qsizetype i=0;i<moons.size();++i){
        const auto& m=moons[i];
        const auto distance=std::hypot(m.x,m.y/d.aspect);
        const auto angle=std::atan2(m.y/d.aspect,m.x);
        const double gap=(distance-1)/std::hypot(std::cos(angle),std::sin(angle)/d.aspect);
        const auto kind=m.front>0?QString("过盘"):QString("行星掩卫星");
        emitState(m.name,kind+" · 外接触",gap<m.radius);
        emitState(m.name,kind+" · 内接触",gap< -m.radius);
        emitState(m.name,"进入行星影（中心）",!m.illuminated);
        emitState(m.name,"影过盘（影中心）",m.hasShadow);
        for(qsizetype j=0;j<i;++j){
            const auto& n=moons[j];
            const Vec delta{m.x-n.x,m.y-n.y,m.front-n.front};
            const auto sep=std::hypot(delta.x,delta.y);
            const auto ordered=[&](bool direct){return direct?m.name+" / "+n.name:n.name+" / "+m.name;};
            if(m.illuminated&&n.illuminated&&m.visible&&n.visible)
                emitState(ordered(delta.z>0),"卫星互掩",sep<m.radius+n.radius);
            const double along=delta.dot(sun);
            const double sunCone=std::abs(along)*std::tan(d.solarHalfAngle*DEG2RAD);
            const double perpendicular=(delta-sun*along).norm();
            const double front=along>0?m.radius:n.radius, back=along>0?n.radius:m.radius;
            if(m.visible&&n.visible){
                emitState(ordered(along>0),"卫星互食 · 半影",perpendicular<front+sunCone+back);
                emitState(ordered(along>0),"卫星互食 · 本影",front>sunCone&&perpendicular<front-sunCone+back);
            }
        }
    }
    return present;
}

QVector<Event> moonEvents(const QString& body,const QDateTime& start,const QDateTime& end,Site site,const Progress& update){
    if(!satelliteBodies().contains(body))throw std::runtime_error("请选择有卫星轨道数据的行星");
    const auto count=start.msecsTo(end);
    if(count>7*86400000LL)throw std::runtime_error("卫星事件每次最多搜索 7 天");
    constexpr qint64 step=15000;
    QMap<State,QDateTime> active;
    QVector<Event> out;
    auto prev=moonStates(body,start,site);
    for(const auto& key:prev)active.insert(key,start);
    for(qint64 left=0,right=std::min(step,count);left<count;left=right,right=std::min(right+step,count)){
        if(left%(step*20)==0)report(update,int(left/1000),int(count/1000));
        auto next=moonStates(body,start.addMSecs(right),site);
        for(const auto& key:(prev-next)|(next-prev)){
            const bool entering=next.contains(key);
            qint64 low=left,high=right;
            while(high-low>1000){
                const auto mid=(low+high)/2;
                if(moonStates(body,start.addMSecs(mid),site).contains(key)==entering)high=mid;
                else low=mid;
            }
            const auto contact=start.addMSecs((low+high)/2);
            if(entering)active[key]=contact;
            else{
                const auto first=active.take(key);
                out.append({first,{},contact,key.first,key.second,first==start?"搜索开始时已发生":"地心几何接触估算"});
            }
        }
        prev=std::move(next);
    }
    for(auto it=active.cbegin();it!=active.cend();++it)
        out.append({it.value(),{},end,it.key().first,it.key().second,"搜索结束时仍在发生"});
    return out;
}
}

QVector<Event> plan(Plan mode,const QString& body,const QDateTime& start,const QDateTime& end,Site site,Progress update){
    auto first=time(start), last=time(end);
    const auto station=observer(site);
    if(first.ut>=last.ut||last.ut-first.ut>3661)throw std::runtime_error("请选择有效时间范围（最长 10 年）");
    report(update,0,100);
    QVector<Event> events;
    auto single=[&](astro_time_t t,const QString& target,const QString& kind,const QString& info={}){
        if(t.ut>=first.ut&&t.ut<=last.ut)events.append({{},date(t),{},target,kind,info});
    };
    auto span=[&](astro_time_t begin,astro_time_t peak,astro_time_t finish,const QString& target,const QString& kind,const QString& info={}){
        if(finish.ut>=first.ut&&begin.ut<=last.ut)events.append({date(begin),date(peak),date(finish),target,kind,info});
    };
    if(mode==Plan::SatelliteEvents){
        events=moonEvents(body,start,end,site,update);
    }else if(mode==Plan::Horizon||mode==Plan::Twilight){
        if(last.ut-first.ut>367)throw std::runtime_error("升落和曙暮光每次最多搜索 366 天");
        const auto object=mode==Plan::Twilight?BODY_SUN:Astronomy_BodyCode(body.toLatin1().constData());
        for(double offset=0;offset<last.ut-first.ut;offset+=1){
            report(update,int(offset),int(std::ceil(last.ut-first.ut)));
            auto t=Astronomy_AddDays(first,offset);
            const double limit=std::min(1.,last.ut-t.ut);
            const auto add=[&](const astro_search_result_t& result,const QString& kind,const QString& details={}){
                if(result.status==ASTRO_SUCCESS&&result.time.ut<t.ut+limit)
                    single(result.time,bodyLabel(mode==Plan::Twilight?"Sun":body),kind,details);
            };
            if(mode==Plan::Horizon){
                add(Astronomy_SearchRiseSet(object,station,DIRECTION_RISE,t,limit),"升起");
                add(Astronomy_SearchRiseSet(object,station,DIRECTION_SET,t,limit),"落下");
                const auto high=Astronomy_SearchHourAngle(object,station,0,t);
                if(high.status==ASTRO_SUCCESS&&high.time.ut<t.ut+limit)
                    single(high.time,bodyLabel(body),"上中天",QString("高度 %1°").arg(high.hor.altitude,0,'f',2));
            }else{
                const QStringList labels{"民用","航海","天文"};
                for(int i=0;i<3;++i){
                    const auto angle=-(i+1)*6;
                    add(Astronomy_SearchAltitude(object,station,DIRECTION_RISE,t,limit,angle),labels[i]+"曙光");
                    add(Astronomy_SearchAltitude(object,station,DIRECTION_SET,t,limit,angle),labels[i]+"暮光");
                }
            }
        }
    }else if(mode==Plan::MoonPhases){
        const QStringList phases{"朔","上弦","望","下弦"};
        for(auto phase=Astronomy_SearchMoonQuarter(first);phase.status==ASTRO_SUCCESS&&phase.time.ut<=last.ut;phase=Astronomy_NextMoonQuarter(phase)){
            report(update,int(phase.time.ut-first.ut),int(std::ceil(last.ut-first.ut)));
            single(phase.time,"月球",phases.value(phase.quarter));
        }
    }else{
        const auto from=Astronomy_AddDays(first,-1);
        for(auto solar=Astronomy_SearchLocalSolarEclipse(from,station);solar.status==ASTRO_SUCCESS&&solar.partial_begin.time.ut<=last.ut;
            solar=Astronomy_NextLocalSolarEclipse(solar.peak.time,station)){
            report(update,20,100);
            const auto label=eclipseName(solar.kind);
            span(solar.partial_begin.time,solar.peak.time,solar.partial_end.time,"太阳","日"+label,
                 QString("站心食甚遮掩 %1 · 太阳高度 %2°").arg(percentage(solar.obscuration)).arg(solar.peak.altitude,0,'f',1));
            if(solar.kind==ECLIPSE_TOTAL||solar.kind==ECLIPSE_ANNULAR)
                span(solar.total_begin.time,solar.peak.time,solar.total_end.time,"太阳",label+"阶段","站心接触");
        }
        for(auto lunar=Astronomy_SearchLunarEclipse(from);lunar.status==ASTRO_SUCCESS&&lunar.peak.ut-1<=last.ut;
            lunar=Astronomy_NextLunarEclipse(lunar.peak)){
            report(update,55,100);
            const double altitude=horizon(BODY_MOON,lunar.peak,station);
            const auto label=eclipseName(lunar.kind);
            const auto stage=[&](double minutes,const QString& name){
                if(minutes>0)span(Astronomy_AddDays(lunar.peak,-minutes/1440.),lunar.peak,Astronomy_AddDays(lunar.peak,minutes/1440.),
                    "月球",name,QString("食甚月面高度 %1°").arg(altitude,0,'f',1));
            };
            stage(lunar.sd_penum,"月食 · 半影阶段");
            stage(lunar.sd_partial,"月食 · 本影阶段");
            stage(lunar.sd_total,"月"+label+" · 全食阶段");
        }
        for(auto target:{BODY_MERCURY,BODY_VENUS}){
            report(update,80,100);
            for(auto transit=Astronomy_SearchTransit(target,from);transit.status==ASTRO_SUCCESS&&transit.start.ut<=last.ut;
                transit=Astronomy_NextTransit(target,transit.peak)){
                const double altitude=horizon(BODY_SUN,transit.peak,station);
                span(transit.start,transit.peak,transit.finish,bodyLabel(Astronomy_BodyName(target)),"行星凌日",
                    QString("地心接触 · 食甚站心太阳高度 %1°").arg(altitude,0,'f',1));
            }
        }
    }
    std::stable_sort(events.begin(),events.end(),[](const auto& a,const auto& b){
        return (a.start.isValid()?a.start:a.peak)<(b.start.isValid()?b.start:b.peak);
    });
    report(update,100,100);
    return events;
}
}
