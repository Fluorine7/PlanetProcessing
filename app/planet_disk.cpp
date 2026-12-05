#include "planet_disk.h"
#include "work_progress.h"
#include "map_ephemeris.h"
#include "observing_body.h"
#include "observing_overlay.h"
#include <QTemporaryDir>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonArray>
#include <QSaveFile>
#include "observation.h"
#include "solar.hpp"
#include <iostream>
#include <omp.h>

namespace {
constexpr double rad=sms::pi/180.;
struct Point {double x,y;};
// X points right in the north-up view. Y is the polar axis and Z is the
// equatorial direction on the central meridian. Depth is positive toward Earth.
struct Surface {double x,y,z;};
struct Disk {
    double cx,cy,rx,ry,cosP,sinP,cosB,sinB;
    bool inverse(int x,int y,Surface& s) const {
        const double dx=x-cx,dy=y-cy;
        const double u=(dx*cosP+dy*sinP)/rx,v=(dx*sinP-dy*cosP)/ry;
        const double zz=1-u*u-v*v;if(zz<0)return false;
        const double depth=std::sqrt(zz);s={u,v*cosB+depth*sinB,depth*cosB-v*sinB};return true;
    }
    Point project(Surface s,double& depth) const {
        depth=s.y*sinB+s.z*cosB;const double u=rx*s.x,v=ry*(s.y*cosB-s.z*sinB);
        return {cx+u*cosP+v*sinP,cy+u*sinP-v*cosP};
    }
};
Disk geometry(const sms::Image& im,const Params& p,bool saturn,QJsonObject* record=nullptr){
    double x=number(p,"cx",-1,-1,64000),y=number(p,"cy",-1,-1,64000),r=number(p,"radius",0,0,64000);
    const double ratio=number(p,"ratio",1,.5,1),pa=number(p,"pa",0,-180,180),lat=number(p,"latitude",0,-90,90);
    if(x<0||y<0||r==0){
        const auto ring=saturn?fitSaturnOutline(im,ratio,pa*rad,true):std::optional<SaturnOutline>{};
        if(ring){
            if(x<0)x=ring->x;
            if(y<0)y=ring->y;
            if(r==0)r=ring->radius;
        }else{
            solar::Image mono;mono.w=im.w;mono.h=im.h;mono.p=sms::gray(im).p;
            const auto detected=solar::detectDisk(mono);
            if(!detected.valid)throw std::runtime_error("无法自动拟合完整盘缘，请载入盘面测量，或在预览中设置圆心和赤道半径");
            if(x<0)x=detected.x;if(y<0)y=detected.y;if(r==0)r=detected.r;
        }
    }
    if(x>=im.w||y>=im.h||r<1)throw std::runtime_error("圆心超出图像或半径小于 1 px");
    if(record)*record={{"cx",x},{"cy",y},{"equatorial_radius_px",r},{"apparent_polar_radius_px",r*ratio},
        {"north_clockwise_deg",pa},{"disk_center_latitude_deg",lat},{"width",im.w},{"height",im.h}};
    return {x,y,r,r*ratio,std::cos(pa*rad),std::sin(pa*rad),std::cos(lat*rad),std::sin(lat*rad)};
}
double radiansPerMinute(const Params& p){
    // Same approximate sidereal periods as PlanetCapture's derotation planner.
    static const QMap<QString,double> hours{{"木星 III",9.925},{"火星",24.6229},{"土星近似",10.7},{"天王星",17.24},{"海王星",16.11}};
    const auto body=p.value("body","木星 III"),direction=p.value("direction","向右");
    if(!hours.contains(body)||(direction!="向右"&&direction!="向左"))throw std::runtime_error("不支持的自转模型或方向");
    return (direction=="向左"?-1.:1.)*2*sms::pi/(60*hours[body]);
}
struct Turn {
    double c,s;
    explicit Turn(double angle):c(std::cos(angle)),s(std::sin(angle)){}
    Surface source(Surface dest) const{return {dest.x*c-dest.z*s,dest.y,dest.x*s+dest.z*c};}
};
bool inFrame(Point q,const sms::Image& im){return q.x>=0&&q.y>=0&&q.x<=im.w-1&&q.y<=im.h-1;}
sms::Image rotate(const sms::Image& im,const Disk& disk,double angle){
    sms::Image out=im;if(!angle)return out;
    const Turn turn(angle);
    #pragma omp parallel for if(im.p.size()>450000)
    for(int y=0;y<im.h;++y)for(int x=0;x<im.w;++x){
        Surface dest;if(!disk.inverse(x,y,dest))continue;
        double depth;const Point src=disk.project(turn.source(dest),depth);auto* pixel=&out.at(x,y);
        if(depth>0&&inFrame(src,im))im.samplePixel(float(src.x),float(src.y),pixel,sms::Resampling::Cubic);
        else std::fill_n(pixel,im.c,0.f);
    }
    return out;
}
template<class Visit>
void projectedPixels(const sms::Image& im,const Disk& disk,int w,double cm,const QString& direction,double minimum,Visit visit){
    const int h=w/2;cm*=rad;
    if(direction!="向左"&&direction!="向右")throw std::runtime_error("经度方向不正确");
    const double sign=direction=="向左"?-1.:1.;
    std::vector<double> sine(w),cosine(w);
    for(int x=0;x<w;++x){const double a=sign*((x+.5)*2*sms::pi/w-cm);sine[x]=std::sin(a);cosine[x]=std::cos(a);}
    #pragma omp parallel for if(w*h>150000)
    for(int y=0;y<h;++y){
        const double lat=(.5-(y+.5)/h)*sms::pi,sl=std::sin(lat),cl=std::cos(lat);
        for(int x=0;x<w;++x){double depth;const Point q=disk.project({cl*sine[x],sl,cl*cosine[x]},depth);
            if(depth>minimum&&inFrame(q,im))visit(x,y,q,depth);}
    }
}
sms::Image mapDisk(const sms::Image& im,const Disk& disk,const Params& p){
    const int w=int(number(p,"map-width",720,64,4096));sms::Image out(w,w/2,im.c);
    projectedPixels(im,disk,w,number(p,"meridian",0,0,360),p.value("lon-direction","向左"),0,[&](int x,int y,Point q,double){
        im.samplePixel(float(q.x),float(q.y),&out.at(x,y),sms::Resampling::Cubic);
    });
    return out;
}
void grid(sms::Image& im,const Disk& disk,double step){
    // Mark parallels and meridians by projecting curves; screen spacing stays
    // subpixel even on large disks, without scanning a bounding box per curve.
    auto mark=[&](Point q){
        int x=int(std::lround(q.x)),y=int(std::lround(q.y));
        if(x<0||x>=im.w||y<0||y>=im.h)return;
        if(im.c==1)im.at(x,y)=1;
        else{im.at(x,y,0)=.1f;im.at(x,y,1)=1.f;im.at(x,y,2)=.6f;}
    };
    const int n=std::max(180,int(std::ceil(2*sms::pi*disk.rx*1.5)));
    std::vector<Point> meridians,parallels;
    for(double a=0;step>0&&a<180;a+=step){
        meridians.push_back({std::sin(a*rad),std::cos(a*rad)});
        if(a)meridians.push_back({-std::sin(a*rad),std::cos(a*rad)});
    }
    if(step>0)meridians.push_back({0,-1});
    for(double b=0;step>0&&b<90;b+=step){
        parallels.push_back({std::sin(b*rad),std::cos(b*rad)});
        if(b)parallels.push_back({-std::sin(b*rad),std::cos(b*rad)});
    }
    for(int i=0;i<=n;++i){
        const double lon=2*sms::pi*i/n,lat=lon*.5-sms::pi*.5;
        const double sl=std::sin(lon),cl=std::cos(lon),sb=std::sin(lat),cb=std::cos(lat);
        for(auto m:meridians){double z;auto q=disk.project({cb*m.x,sb,cb*m.y},z);if(z>=0)mark(q);}
        for(auto b:parallels){double z;auto q=disk.project({b.y*sl,b.x,b.y*cl},z);if(z>=0)mark(q);}
        const double u=disk.rx*cl,v=disk.ry*sl;
        mark({disk.cx+u*disk.cosP+v*disk.sinP,disk.cy+u*disk.sinP-v*disk.cosP});
    }
}
}

QJsonObject planetAtlas(const QString& source,const QString& output,const Params& p){
    const auto csv=p.value("ephemeris");MapEphemeris table(csv,p.value("cm-system","CM III"));
    const double maxGap=60*number(p,"max-gap",30,.01,240),cutoff=number(p,"min-depth",.1,0,.95),power=number(p,"limb-power",1,0,6);
    const int w=int(number(p,"map-width",720,64,4096)),h=w/2;const auto direction=p.value("lon-direction","向左");
    sms::SerReader reader(source.toStdWString());sms::Options options;
    options.first=int(number(p,"first",0,0,INT_MAX));options.last=int(number(p,"last",-1,-1,INT_MAX));options.step=int(number(p,"step",1,1,100000));
    const auto indices=sms::frameIndices(reader.info,options);
    if(indices.size()<2)throw std::runtime_error("地图拼接至少需要两幅带拍摄 UTC 的 FITS 图像");
    struct Entry {sms::fs::path file;quint64 utc;double cm;};
    std::vector<Entry> inputs;
    uint64_t first=UINT64_MAX,last=0;
    for(auto index:indices){
        const auto path=reader.imagePath(index);if(!sms::isFitsPath(path))throw std::runtime_error("地图序列中的每一项都应为带 UTC 的 FITS");
        const auto obs=sms::readObservation(path);if(!obs.ticks)throw std::runtime_error("有 FITS 缺少可用的拍摄 UTC");
        const auto known=observationBody(QString::fromStdString(obs.object));
        if(!known.isEmpty()&&known.compare(table.body,Qt::CaseInsensitive)!=0)throw std::runtime_error("图像 OBJECT 和星历天体不一致");
        inputs.push_back({path,obs.ticks,table.meridian(obs.ticks,maxGap)});first=std::min(first,obs.ticks);last=std::max(last,obs.ticks);
    }
    const size_t cells=size_t(w)*h;std::vector<double> weights(cells),sum;std::vector<uint32_t> contributors(cells);
    QJsonArray observations;int channels=0;
    pp::workProgress("投影并拼接行星图",0,inputs.size());
    for(const auto& entry:inputs){
        const auto image=sms::readImage(entry.file);
        if(!channels){channels=image.c;sum.resize(cells*channels);}
        if(channels!=image.c)throw std::runtime_error("地图序列混用了单色和 RGB 图像，请先统一通道");
        QJsonObject row;const auto disk=geometry(image,p,observationBody(table.body)=="Saturn",&row);
        projectedPixels(image,disk,w,entry.cm,direction,cutoff,[&](int x,int y,Point q,double depth){
            float values[3]{};image.samplePixel(float(q.x),float(q.y),values,sms::Resampling::Cubic);
            const double weight=power==1?depth:std::pow(depth,power);const size_t pixel=size_t(y)*w+x;
            weights[pixel]+=weight;++contributors[pixel];for(int c=0;c<channels;++c)sum[pixel*channels+c]+=weight*values[c];
        });
        row["file"]=QString::fromStdWString(entry.file.wstring());row["utc"]=QString::fromStdString(sms::utcString(entry.utc));
        row["central_meridian_deg"]=entry.cm;observations.append(row);
        pp::workProgress("投影并拼接行星图",observations.size(),inputs.size());
    }
    sms::Image atlas(w,h,channels),coverage(w,h);size_t covered=0;
    for(size_t i=0;i<cells;++i){
        if(!contributors[i])continue;++covered;coverage.p[i]=float(double(contributors[i])/inputs.size());
        for(int c=0;c<channels;++c)atlas.p[i*channels+c]=float(sum[i*channels+c]/weights[i]);
    }
    if(!covered)throw std::runtime_error("没有任何地图像素获得有效覆盖，请检查盘面测量和边缘阈值");
    const auto target=QFileInfo(output).absoluteFilePath();const auto parent=QFileInfo(target).absoluteDir();
    QTemporaryDir stage(parent.filePath(".pp-atlas-XXXXXX"));if(!stage.isValid())throw std::runtime_error("无法创建地图输出目录");
    const auto span=sms::spanObservation({},first,last);
    sms::writeFits(stage.filePath("atlas.fits").toStdWString(),atlas,span);
    sms::writeFits(stage.filePath("coverage.fits").toStdWString(),coverage,span);
    QJsonObject info{{"file",QDir(target).filePath("atlas.fits")},{"coverage",QDir(target).filePath("coverage.fits")},{"source",source},
        {"body",table.body},{"ephemeris",csv},{"central_meridian_system",table.system},{"longitude_increases",direction},
        {"width",w},{"height",h},{"covered_fraction",double(covered)/cells},{"frames",qint64(inputs.size())},
        {"min_depth",cutoff},{"limb_power",power},{"coverage_units","fraction of input observations covering each map pixel"},
        {"projection","equirectangular, north up, column centers increase 0 to 360 degrees"},{"observations",observations}};
    QFile record(stage.filePath("atlas.json"));const auto bytes=QJsonDocument(info).toJson();
    if(!record.open(QIODevice::WriteOnly)||record.write(bytes)!=bytes.size()||!record.flush())throw std::runtime_error("无法写入地图测量记录");
    record.close();if(!QDir().rename(stage.path(),target))throw std::runtime_error("无法发布地图目录，请使用新路径");
    stage.setAutoRemove(false);info.remove("observations");return info;
}

sms::Image planetImage(sms::Image image,const QString& op,const Params& p,sms::Observation& observation,QJsonObject* record){
    if(op=="longitude-rate"){
        const double hours=number(p,"reference-hours",9.925,.01,100000),lat=number(p,"latitude",0,-90,90);
        const double a=number(p,"equator-km",71492,1,1000000)*1000,ratio=number(p,"polar-ratio",.93512,.1,1);
        const double s=std::sin(lat*rad),radius=a*std::cos(lat*rad)/std::sqrt(1-(1-ratio*ratio)*s*s);
        if(std::abs(lat)==90)throw std::runtime_error("极点没有可用于漂移换算的经度圈");
        const double sidereal=8640/hours,sign=p.value("direction","逆自转（木星西经）")=="顺自转"?1:-1;
        const double input=number(p,"value",0,-1000000,1000000);
        const auto unit=p.value("unit","经度漂移（°/日）");
        double change=sign*input;
        if(unit=="相对风速（m/s，顺自转为正）")change=input*86400/(radius*rad);
        else if(unit=="特征恒星周期（小时）"){
            if(input<=0)throw std::runtime_error("请输入正的恒星周期");
            change=8640/input-sidereal;
        }else if(unit!="经度漂移（°/日）")throw std::runtime_error("未知漂移单位");
        if(sidereal+change<=0)throw std::runtime_error("此换算要求特征沿天体自转方向运行，且角速度大于零");
        if(record)*record={{"format","planetprocessing-rate-1"},{"latitude",lat},{"reference_hours",hours},
             {"longitude_positive",sign>0?"prograde":"retrograde"},{"degrees_per_day",sign*change},
             {"prograde_m_s",change*rad*radius/86400},{"sidereal_hours",8640/(sidereal+change)},{"parallel_radius_km",radius/1000}};
        return image;
    }
    if(op=="latitude-convert"){
        const double input=number(p,"input-lat",0,-90,90),ratio=number(p,"polar-ratio",1,.1,1);
        const bool geo=p.value("from","行星地理纬度")=="行星地理纬度";const double q=ratio*ratio;
        const double result=std::atan2(std::sin(input*rad)*(geo?q:1),std::cos(input*rad)*(geo?1:q))/rad;
        if(record)*record={{"format","planetprocessing-latitude-1"},{"polar_ratio",ratio},{"planetographic_deg",geo?input:result},{"planetocentric_deg",geo?result:input}};
        return image;
    }
    if(op=="surface-distance"){
        const double a=number(p,"lat1",0,-90,90)*rad,b=number(p,"lat2",0,-90,90)*rad;
        const double l1=number(p,"lon1",0,0,360),l2=number(p,"lon2",0,0,360),delta=std::remainder(l2-l1,360.)*rad;
        const double x=std::cos(b)*std::sin(delta),y=std::cos(a)*std::sin(b)-std::sin(a)*std::cos(b)*std::cos(delta);
        const double dot=std::sin(a)*std::sin(b)+std::cos(a)*std::cos(b)*std::cos(delta);
        const double angle=std::atan2(std::hypot(x,y),dot),radius=number(p,"km-radius",0,0,1000000);
        if(record)*record={{"format","planetprocessing-distance-1"},{"lat1",a/rad},{"lon1",l1},{"lat2",b/rad},{"lon2",l2},
            {"angular_distance_deg",angle/rad},{"reference_radius_km",radius},{"arc_km",radius>0?QJsonValue(radius*angle):QJsonValue(QJsonValue::Null)}};
        return image;
    }
    if(op=="satellite-offset"){
        const double x1=number(p,"x1",-1,-1,image.w-1),y1=number(p,"y1",-1,-1,image.h-1);
        const double x2=number(p,"x2",-1,-1,image.w-1),y2=number(p,"y2",-1,-1,image.h-1);
        const double dx=x2-x1,dy=y2-y1,north=number(p,"north",0,-180,180)*rad,scale=number(p,"scale",0,0,60);
        if(std::min({x1,y1,x2,y2})<0||scale<=0)throw std::runtime_error("请先选取参考点、卫星中心，并填写实测像元尺度");
        const double dn=(dx*std::sin(north)-dy*std::cos(north))*scale;
        const bool eastRight=p.value("east")=="顺时针 90°";
        const double de=(dx*std::cos(north)+dy*std::sin(north))*scale*(eastRight?1:-1);
        if(!dx&&!dy)throw std::runtime_error("参考点和卫星位置相同，无法确定位置角");
        if(record)*record={{"format","planetprocessing-offset-1"},{"x1",x1},{"y1",y1},{"x2",x2},{"y2",y2},{"arcsec_per_pixel",scale},
            {"celestial_north_clockwise_deg",north/rad},{"east_clockwise_from_north",eastRight},{"east_arcsec",de},{"north_arcsec",dn},
            {"separation_arcsec",std::hypot(de,dn)},{"position_angle_deg",std::fmod(std::atan2(de,dn)/rad+360.,360.)}};
        return image;
    }
    auto body=observationBody(p.value("body"));
    if(body.isEmpty())body=observationBody(QString::fromStdString(observation.object));
    if(body.isEmpty())body=observationBody(p.value("source-file"));
    const Disk disk=geometry(image,p,op=="saturn-rings"||body=="Saturn",record);
    if(op=="saturn-rings"){
        const double inner=number(p,"inner",1.24,1.001,5),outer=number(p,"outer",2.27,1.001,5);
        if(inner>=outer)throw std::runtime_error("内缘须位于外缘以内");
        for(double radius:{inner*disk.rx,outer*disk.rx}){
            const int samples=std::max(64,int(std::ceil(4*sms::pi*radius)));
            for(int i=0;i<samples;++i){
                const double angle=2*sms::pi*i/samples,u=radius*std::cos(angle),z=radius*std::sin(angle),v=-z*disk.sinB;
                if(z<0&&u*u/(disk.rx*disk.rx)+v*v/(disk.ry*disk.ry)<1)continue;
                const auto x=int(std::lround(disk.cx+u*disk.cosP+v*disk.sinP)),y=int(std::lround(disk.cy+u*disk.sinP-v*disk.cosP));
                if(x<0||x>=image.w||y<0||y>=image.h)continue;
                if(image.c==3){image.at(x,y,0)=.15f;image.at(x,y,1)=1;image.at(x,y,2)=.85f;}else image.at(x,y)=1;
            }
        }
        if(record){(*record)["inner_semimajor_px"]=inner*disk.rx;(*record)["outer_semimajor_px"]=outer*disk.rx;
            (*record)["inner_semiminor_px"]=inner*disk.rx*std::abs(disk.sinB);(*record)["outer_semiminor_px"]=outer*disk.rx*std::abs(disk.sinB);}
        return image;
    }
    if(op=="diskgrid"){
        const double step=number(p,"grid",30,0,90);
        if(step>0&&step<1)throw std::runtime_error("经纬网间隔须为 0 或至少 1°");
        grid(image,disk,step);return image;
    }
    if(op=="diskmap"){
        if(record){
            (*record)["central_meridian_deg"]=number(p,"meridian",0,0,360);
            (*record)["central_meridian_system"]=p.value("cm-system","未指定");
            (*record)["longitude_increases"]=p.value("lon-direction","向左");
            (*record)["projection"]="equirectangular";
        }
        return mapDisk(image,disk,p);
    }
    const double rate=radiansPerMinute(p);
    if(op=="derotate"){
        const auto minutes=number(p,"minutes",0,-240,240);
        if(record){
            (*record)["offset_minutes"]=minutes;
            (*record)["rotation_degrees"]=rate*minutes/rad;
            if(observation.ticks)(*record)["input_utc_ticks"]=QString::number(observation.ticks);
        }
        if(minutes){
            const auto target=observation.ticks?qint64(observation.ticks)+qint64(std::llround(minutes*600000000.)):0;
            observation=sms::referenceObservation(observation,uint64_t(target),"derotation reference");
        }
        if(record&&observation.ticks)(*record)["reference_utc_ticks"]=QString::number(observation.ticks);
        return rotate(image,disk,rate*minutes);
    }
    const QString green=p.value("green"),blue=p.value("blue");
    if(green.isEmpty()!=blue.isEmpty())throw std::runtime_error("独立分色输入需要同时选择绿、蓝两张图像");
    double redMinutes=number(p,"r-offset",0,-240,240),blueMinutes=number(p,"b-offset",0,-240,240);
    const bool fromFits=p.value("rgb-time","手动时间差")=="读取三幅 FITS 的 UTC";
    if(fromFits&&green.isEmpty())throw std::runtime_error("自动计算时间差需要三幅带 UTC 的独立单色 FITS");
    if(!green.isEmpty()){
        sms::Observation gt,bt;
        auto g=sms::readImage(green.toStdWString(),&gt),b=sms::readImage(blue.toStdWString(),&bt);
        if(image.c!=1||g.c!=1||b.c!=1||g.w!=image.w||g.h!=image.h||b.w!=image.w||b.h!=image.h)
            throw std::runtime_error("独立 R、G、B 必须是同尺寸且已对齐的单通道图像");
        if(fromFits){
            if(!observation.ticks||!gt.ticks||!bt.ticks)throw std::runtime_error("红、绿、蓝三幅 FITS 都需要有效 UTC 时间");
            redMinutes=double(qint64(gt.ticks)-qint64(observation.ticks))/600000000.;
            blueMinutes=double(qint64(gt.ticks)-qint64(bt.ticks))/600000000.;
            if(std::max(std::abs(redMinutes),std::abs(blueMinutes))>240)throw std::runtime_error("FITS 曝光时间差超过支持的 240 分钟");
        }
        observation=std::move(gt);
        std::erase_if(observation.cards,[](const auto& card){return card.starts_with("FILTER  ");});
        sms::Image rgb(image.w,image.h,3);
        for(size_t i=0;i<image.p.size();++i){rgb.p[3*i]=image.p[i];rgb.p[3*i+1]=g.p[i];rgb.p[3*i+2]=b.p[i];}
        image=std::move(rgb);
    }
    if(image.c!=3)throw std::runtime_error("请选择 RGB 图像，或以红通道为输入并指定绿、蓝通道");
    if(record){
        (*record)["red_offset_minutes"]=redMinutes;(*record)["blue_offset_minutes"]=blueMinutes;
        (*record)["red_rotation_degrees"]=rate*redMinutes/rad;(*record)["blue_rotation_degrees"]=rate*blueMinutes/rad;
        (*record)["time_source"]=fromFits?"FITS UTC":"manual";
        if(observation.ticks)(*record)["reference_utc_ticks"]=QString::number(observation.ticks);
    }
    sms::Image out=image;
    for(int ch:{0,2}){
        const double a=rate*(ch==0?redMinutes:blueMinutes);if(!a)continue;
        const Turn turn(a);
        #pragma omp parallel for if(image.p.size()>450000)
        for(int y=0;y<image.h;++y)for(int x=0;x<image.w;++x){Surface dest;if(!disk.inverse(x,y,dest))continue;
            double z;auto q=disk.project(turn.source(dest),z);
            out.at(x,y,ch)=z>0&&inFrame(q,image)?image.sample(float(q.x),float(q.y),ch,sms::Resampling::Cubic):0.f;}
    }
    return out;
}

sms::Image derotateStack(const QString& source,const Params& p,QJsonObject& record){
    sms::SerReader reader(source.toStdWString());
    sms::Options selection;
    auto integer=[&](const QString& name,int initial,int lo,int hi){
        const auto value=number(p,name,initial,lo,hi);
        if(value!=std::floor(value))throw std::runtime_error("帧范围及步长必须是整数");
        return int(value);
    };
    selection.first=integer("first",0,0,1000000000);
    selection.last=integer("last",-1,-1,1000000000);
    selection.step=integer("step",1,1,100000);
    const auto indices=sms::frameIndices(reader.info,selection);
    const auto count=indices.size();
    if(count<2)throw std::runtime_error("自转叠加至少需要两帧，请调整范围或步长");
    const uint32_t ref=indices[count/2];const double rate=radiansPerMinute(p);
    double dt=number(p,"interval",0,0,86400);
    const bool fitsTimes=dt==0 && sms::isFitsPath(reader.imagePath(ref));
    const bool ticks=dt==0 && (reader.info.hasTimestamps || fitsTimes);
    if(!ticks&&dt==0 && reader.info.nominalFps>0)dt=1./reader.info.nominalFps;
    if(!ticks && !(dt>0))throw std::runtime_error("素材没有帧时间，请输入相邻图像中点之间的秒数");
    const auto referenceTime=sms::readObservation(reader.imagePath(ref));
    const auto refTicks=fitsTimes?referenceTime.ticks:reader.timestamp(ref);
    if(fitsTimes&&!refTicks)throw std::runtime_error("参考 FITS 缺少可用 UTC，请核对 DATE-AVG、DATE-OBS、TIMESYS，或指定帧间隔");
    const bool saturn=observationBody(p.value("body"))=="Saturn";
    auto reference=reader.frame(ref);const auto outDisk=geometry(reference,p,saturn,&record);
    sms::Image sum(reference.w,reference.h,reference.c);std::vector<float> weights(size_t(sum.w)*sum.h);
    const int left=std::max(0,int(std::floor(outDisk.cx-outDisk.rx)));
    const int top=std::max(0,int(std::floor(outDisk.cy-outDisk.rx)));
    const int right=std::min(sum.w-1,int(std::ceil(outDisk.cx+outDisk.rx)));
    const int bottom=std::min(sum.h-1,int(std::ceil(outDisk.cy+outDisk.rx)));
    const int width=right-left+1;
    const auto cells=size_t(width)*(bottom-top+1);
    const int workers=std::min({8,omp_get_max_threads(),std::max(1,int(cells/12000))});
    // Reuse reference surface coordinates across frames without allocating an
    // unbounded three-double buffer for large lunar/planetary images.
    std::vector<Surface> surface;
    if(cells<=32*1024*1024/sizeof(Surface)){
        surface.resize(cells);
        for(int y=top;y<=bottom;++y)for(int x=left;x<=right;++x){
            auto& dest=surface[size_t(y-top)*width+x-left];
            if(!outDisk.inverse(x,y,dest))dest.x=2;
        }
    }
    const bool fixed=number(p,"cx",-1,-1,64000)>=0 && number(p,"cy",-1,-1,64000)>=0 && number(p,"radius",0,0,64000)>0;
    uint64_t previous=0,first=0;
    pp::workProgress("序列自转校正与叠加",0,count);
    for(size_t ordinal=0;ordinal<count;++ordinal){
        const auto i=indices[ordinal];
        double seconds=(double(ref)-i)*dt;
        if(ticks){
            const auto t=i==ref?refTicks:fitsTimes?sms::readObservation(reader.imagePath(i)).ticks:reader.timestamp(i);
            if(!t || t<previous)throw std::runtime_error("素材时间戳缺失或倒序，请核对顺序，或明确指定帧间隔");
            if(!ordinal)first=t;previous=t;seconds=(refTicks>=t?double(refTicks-t):-double(t-refTicks))/1e7;
        }
        sms::Image loaded;if(i!=ref)loaded=reader.frame(i);
        const auto& im=i==ref?reference:loaded;
        if(im.w!=sum.w||im.h!=sum.h||im.c!=sum.c)throw std::runtime_error("序列帧尺寸或通道数不同");
        const auto srcDisk=fixed||i==ref?outDisk:geometry(im,p,saturn);
        const Turn turn(rate*seconds/60.);
        #pragma omp parallel for if(workers>1) num_threads(workers) schedule(static)
        for(int y=top;y<=bottom;++y)for(int x=left;x<=right;++x){
            Surface dest;
            if(surface.empty()){if(!outDisk.inverse(x,y,dest))continue;}
            else{dest=surface[size_t(y-top)*width+x-left];if(dest.x==2)continue;}
            double z;const Point q=srcDisk.project(turn.source(dest),z);
            if(z<=0||!inFrame(q,im))continue;float pixel[3];im.samplePixel(float(q.x),float(q.y),pixel,sms::Resampling::Cubic);
            for(int c=0;c<sum.c;++c)sum.at(x,y,c)+=float(z)*pixel[c];
            weights[size_t(y)*sum.w+x]+=float(z);
        }
        if(pp::progressSample(ordinal+1,count))pp::workProgress("序列自转校正与叠加",ordinal+1,count);
    }
    if(ticks&&first==previous)throw std::runtime_error("所有帧的时间戳相同，请指定帧间隔");
    for(size_t i=0;i<weights.size();++i)if(weights[i]>0)
        for(int c=0;c<sum.c;++c)reference.p[i*sum.c+c]=sum.p[i*sum.c+c]/weights[i];
    record["frames"]=qint64(count);record["reference_frame_zero_based"]=qint64(ref);
    record["first_frame_zero_based"]=qint64(indices.front());record["last_frame_zero_based"]=qint64(indices.back());
    record["source_frames"]=qint64(reader.info.frames);record["step"]=selection.step;
    record["time_source"]=fitsTimes?"FITS UTC":ticks?"SER UTC":p.value("interval").toDouble()>0?"user interval":"video fps";
    if(fitsTimes)record["reference_time_keyword"]=QString::fromStdString(referenceTime.basis);
    if(refTicks||referenceTime.ticks)record["reference_utc_ticks"]=QString::number(refTicks?refTicks:referenceTime.ticks);
    record["rotation_degrees_per_minute"]=rate/rad;
    if(ticks){record["first_utc_ticks"]=QString::number(first);record["last_utc_ticks"]=QString::number(previous);}
    if(!ticks)record["interval_seconds"]=dt;
    return reference;
}
