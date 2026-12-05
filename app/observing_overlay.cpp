#include "observing_overlay.h"
#include "core.h"
#include "observing.h"
#include "solar.hpp"
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <algorithm>
#include <optional>

namespace {
constexpr double rad=sms::pi/180.;
struct Geometry {double x,y,r;};

struct RingSeed {Geometry center;double angle;};
std::optional<RingSeed> saturnSeed(const sms::Image& mono,double ratio,double north){
    const double scale=std::min(1.,600./std::max(mono.w,mono.h));
    const auto work=scale<1?sms::resize(mono,qRound(mono.w*scale),qRound(mono.h*scale)):mono;
    std::vector<float> order=work.p;
    auto quantile=[&](double value){
        auto at=order.begin()+qsizetype((order.size()-1)*value);
        std::nth_element(order.begin(),at,order.end());return *at;
    };
    const auto dark=quantile(.10),bright=quantile(.995);
    if(!std::isfinite(bright)||bright-dark<.015)return {};
    const auto floor=dark+.19f*(bright-dark);
    double weight=0,xs=0,ys=0,xx=0,yy=0,xy=0;
    for(int y=0;y<work.h;++y)for(int x=0;x<work.w;++x){
        const double w=std::clamp(double(work.at(x,y)-floor),0.,double(bright-floor));
        weight+=w;xs+=x*w;ys+=y*w;xx+=x*x*w;xy+=x*y*w;yy+=y*y*w;
    }
    if(weight<4)return {};
    const double cx=xs/weight,cy=ys/weight;
    xx=xx/weight-cx*cx;yy=yy/weight-cy*cy;xy=xy/weight-cx*cy;
    const auto anisotropy=std::hypot(xx-yy,2*xy);
    double angle=north;
    if(anisotropy>(xx+yy)*.24){
        const auto major=std::atan2(2*xy,xx-yy)/2;
        angle=north+std::remainder(major-north,sms::pi);
    }
    const double c=std::cos(angle),s=std::sin(angle);
    const auto breadth=std::sqrt(std::max(xx,yy));
    const auto radiusLimit=std::min(std::hypot(work.w,work.h)/2,3*breadth);
    QVector<double> lows,highs;
    for(int u=-4;u<=4;++u){
        const auto along=u*breadth*.045;
        auto intensity=[&](double v){
            return work.sample(float(cx+c*along+s*v),float(cy+s*along-c*v));
        };
        int first=0,last=0,run=0;
        for(int v=-int(radiusLimit);v<=int(radiusLimit);++v){
            if(intensity(v)>=floor){
                if(++run==3)first=v-2;
                if(run>=3)last=v;
            }else if(run>=3){
                if(first<0&&last>0)break;
                run=0;
            }else run=0;
        }
        if(first<0&&last>0){lows<<first;highs<<last;}
    }
    if(lows.size()<5)return {};
    std::sort(lows.begin(),lows.end());std::sort(highs.begin(),highs.end());
    const auto low=lows[lows.size()/2],high=highs[highs.size()/2];
    const auto displacement=(low+high)/2,r=(high-low)/(2*ratio);
    if(r<9||r>breadth*2.7)return {};
    return RingSeed{{(cx+s*displacement)/scale,(cy-c*displacement)/scale,r/scale},angle};
}

Geometry refine(const sms::Image& source,Geometry seed,double ratio,double pa,bool ringed=false){
    const auto scale=std::min(1.,900./std::max(source.w,source.h));
    const auto image=scale<1?sms::resize(sms::gray(source),qRound(source.w*scale),qRound(source.h*scale)):sms::gray(source);
    Geometry fit{seed.x*scale,seed.y*scale,seed.r*scale};
    const double c=std::cos(pa),s=std::sin(pa);
    const double band=std::clamp(fit.r*.16,3.,42.);
    for(int pass=0;pass<4;++pass){
        struct Edge {double angle,radius,weight;};
        QVector<Edge> edges;
        for(int i=0;i<96;++i){
            const double a=i*2*sms::pi/96;
            if(ringed&&std::abs(std::sin(a))<.35)continue;
            const double x=c*std::cos(a)+s*ratio*std::sin(a),y=s*std::cos(a)-c*ratio*std::sin(a);
            const double distance=std::max(1.3,fit.r*.012);
            auto value=[&](double r){return image.sample(float(fit.x+x*r),float(fit.y+y*r));};
            double best=0,at=fit.r;
            for(double r=fit.r-band;r<=fit.r+band;r+=.55){
                if(r<distance||fit.x+x*(r+2*distance)<1||fit.x+x*(r+2*distance)>=image.w-1||
                   fit.y+y*(r+2*distance)<1||fit.y+y*(r+2*distance)>=image.h-1)continue;
                const double inner=.5*(value(r-distance)+value(r-2*distance));
                const double outer=.5*(value(r+distance)+value(r+2*distance));
                const double quality=(inner-outer)*std::max(.35,1-.7*std::abs(r-fit.r)/band);
                if(quality>best){best=quality;at=r;}
            }
            if(best>.018)edges.append({a,at,best});
        }
        if(edges.size()<45)break;
        std::vector<double> radii;
        for(const auto& e:edges)radii.push_back(e.radius);
        auto mid=radii.begin()+radii.size()/2;std::nth_element(radii.begin(),mid,radii.end());
        const auto middle=*mid;
        double total=0,dx=0,dy=0,dr=0;
        for(const auto& e:edges){
            if(std::abs(e.radius-middle)>std::max(2.,fit.r*.09))continue;
            const double w=std::sqrt(e.weight);
            const auto residual=e.radius-fit.r;
            dx+=w*std::cos(e.angle)*residual;dy+=w*std::sin(e.angle)*residual;dr+=w*residual;total+=w;
        }
        if(total<4)break;
        const double east=1.5*dx/total,north=1.5*dy*ratio/total;
        fit.x+=c*east+s*north;fit.y+=s*east-c*north;fit.r+=dr/total;
    }
    if(std::hypot(fit.x-seed.x*scale,fit.y-seed.y*scale)>band||std::abs(fit.r-seed.r*scale)>band)return seed;
    return {fit.x/scale,fit.y/scale,fit.r/scale};
}
}

sms::Image observingOverlay(const sms::Image& src,const Params& p,const sms::Observation& observation,QJsonObject& record){
    using namespace pp::observing;
    const auto id=p.value("target","Jupiter");
    auto configured=p.value("utc").trimmed();
    if(configured.isEmpty()&&observation.ticks)configured=QString::fromStdString(sms::utcString(observation.ticks));
    if(configured.size()>=19&&!configured.endsWith('Z')&&!configured.mid(19).contains('+')&&!configured.mid(19).contains('-'))configured+='Z';
    auto utc=QDateTime::fromString(configured,Qt::ISODateWithMs);
    if(!utc.isValid())utc=QDateTime::fromString(configured,Qt::ISODate);
    if(!utc.isValid())throw std::runtime_error("请输入观测 UTC（例如 2026-11-29T00:15:00Z），或使用带 UTC 的素材");
    const auto diskInfo=disk(id,utc,{number(p,"longitude",0,-180,180),number(p,"latitude-site",0,-90,90),0});
    const double sensor=number(p,"celestial-north",0,-180,180);
    const bool mirrored=p.value("mirrored","0")=="1";
    double angle=std::remainder(sensor+(mirrored?1:-1)*diskInfo.poleAngle,360.);
    double a=angle*rad;
    bool ringAxis=false;
    Geometry g{number(p,"cx",-1,-1,64000),number(p,"cy",-1,-1,64000),number(p,"radius",0,0,64000)};
    if(g.x<0||g.y<0||g.r<1){
        auto mono=sms::gray(src);
        const auto rings=id=="Saturn"?saturnSeed(mono,diskInfo.aspect,a):std::optional<RingSeed>{};
        Geometry seed;
        if(rings){
            seed=rings->center;
            if(p.value("fit-ring-axis","1")=="1"){
                a=rings->angle;angle=std::remainder(a/rad,360.);ringAxis=true;
            }
        }else{
            solar::Image scalar;scalar.w=mono.w;scalar.h=mono.h;scalar.p=std::move(mono.p);
            const auto found=solar::detectDisk(scalar);
            if(!found.valid)throw std::runtime_error("找不到完整盘缘，请输入圆心及赤道半径");
            seed={found.x,found.y,found.r/std::sqrt(diskInfo.aspect)};
        }
        const auto fitted=refine(src,seed,diskInfo.aspect,a,rings.has_value());
        if(g.x<0)g.x=fitted.x;
        if(g.y<0)g.y=fitted.y;
        if(g.r<1)g.r=fitted.r;
    }
    if(g.x>=src.w||g.y>=src.h||g.r<1||g.r>std::max(src.w,src.h)*4.)
        throw std::runtime_error("圆心或半径超出图像支持的范围");
    record={{"format","planetprocessing-disk-calibration/1"},{"source",p.value("source-file")},
        {"cx",g.x},{"cy",g.y},{"equatorial_radius_px",g.r},{"apparent_polar_radius_px",g.r*diskInfo.aspect},
        {"north_clockwise_deg",angle},{"disk_center_latitude_deg",diskInfo.latitude},{"width",src.w},{"height",src.h},
        {"utc",utc.toUTC().toString(Qt::ISODateWithMs)},{"body",id},{"pole_angle_deg",diskInfo.poleAngle},
        {"central_meridian_west_deg",diskInfo.west},{"arcsec_per_px",diskInfo.diameter/(2*g.r)},{"mirrored",mirrored},
        {"ring_axis_fit",ringAxis}};
    const auto direction=[&](QPointF v){
        const double x=v.x()*g.r*(mirrored?-1:1),y=v.y()*g.r;
        return QPointF(g.x+x*std::cos(a)+y*std::sin(a),g.y+x*std::sin(a)-y*std::cos(a));
    };
    QImage diagram(src.w,src.h,QImage::Format_ARGB32_Premultiplied);
    if(diagram.isNull())throw std::runtime_error("图像过大，无法绘制盘面标记");
    diagram.fill(Qt::transparent);
    QPainter painter(&diagram);painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor("#5ae1bc"),std::clamp(g.r/180,1.,3.)));
    QPainterPath outline;
    for(int i=0;i<=360;i+=2){
        const auto xy=direction({std::cos(i*rad),diskInfo.aspect*std::sin(i*rad)});
        if(i)outline.lineTo(xy);else outline.moveTo(xy);
    }
    painter.drawPath(outline);
    painter.drawLine(direction({0,.83*diskInfo.aspect}),direction({0,diskInfo.aspect}));
    if(p.value("view","轮廓与定标")=="叠印表面特征"){
        const auto query=p.value("feature").trimmed();
        auto entries=features(id,utc);
        if(id=="Sun"&&!p.value("solar-regions").isEmpty()){
            QFile bulletin(p.value("solar-regions"));
            if(!bulletin.open(QIODevice::ReadOnly)||bulletin.size()>1024*1024)
                throw std::runtime_error("无法读取 NOAA SRS 公报");
            entries+=solarRegions(bulletin.readAll());
        }
        std::stable_sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.diameter>b.diameter;});
        int points=0;
        const int limit=int(number(p,"labels",12,1,100));
        for(const auto& f:entries){
            if(!query.isEmpty()&&!f.name.contains(query,Qt::CaseInsensitive))continue;
            QPainterPath path;bool continuing=false;
            auto point=f;
            for(const auto& coord:f.outline){
                point.east=coord.x();point.latitude=coord.y();
                bool visible=false;const auto pos=direction(project(point,diskInfo,&visible));
                if(!visible){continuing=false;continue;}
                if(continuing)path.lineTo(pos);else path.moveTo(pos);
                continuing=true;
            }
            painter.setPen(QPen(QColor("#5ae1bc"),1.2));painter.drawPath(path);
            if(!f.positioned||points>=limit)continue;
            bool visible=false;const auto pos=direction(project(f,diskInfo,&visible));
            if(!visible||!diagram.rect().contains(pos.toPoint()))continue;
            painter.setPen(QPen(QColor("#ffd77a"),1.3));painter.drawEllipse(pos,3,3);
            painter.drawText(pos+QPointF(5,-5),f.name);
            ++points;
        }
        record["rendered_labels"]=points;
    }
    if(p.value("view")=="叠印卫星与影点"){
        if(!satelliteBodies().contains(id))throw std::runtime_error("此天体没有可用的行星卫星星历");
        const auto moons=satellites(id,utc);
        int labels=0;
        for(const auto& moon:moons){
            const auto imagePoint=direction({moon.x,moon.y});
            if(moon.hasShadow){
                const auto shadow=direction(moon.shadow);
                if(diagram.rect().contains(shadow.toPoint())){
                    painter.setPen(QPen(QColor("#84d4ef"),1.2));painter.drawEllipse(shadow,4,4);
                    painter.drawText(shadow+QPointF(5,-6),moon.name+" 影");++labels;
                }
            }
            if(moon.visible&&moon.illuminated&&diagram.rect().contains(imagePoint.toPoint())){
                painter.setPen(QPen(QColor("#ffd77a"),1.2));painter.drawEllipse(imagePoint,4,4);
                painter.drawText(imagePoint+QPointF(5,-6),moon.name);++labels;
            }
        }
        record["rendered_labels"]=labels;
    }
    painter.end();
    sms::Image out(src.w,src.h,3);
    #pragma omp parallel for if(src.p.size()>450000)
    for(int y=0;y<src.h;++y){
        const auto* pixels=reinterpret_cast<const QRgb*>(diagram.constScanLine(y));
        for(int x=0;x<src.w;++x){
            const QRgb pixel=pixels[x];const double keep=1-qAlpha(pixel)/255.;
            int channels[]{qRed(pixel),qGreen(pixel),qBlue(pixel)};
            for(int i=0;i<3;++i)out.at(x,y,i)=float(keep*src.at(x,y,src.c==1?0:i)+channels[i]/255.);
        }
    }
    return out;
}
