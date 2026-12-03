#include "core.h"
#include "observation.h"
#include "media.h"
#include <QtCore>
#include <fstream>
#include <iostream>

namespace {
void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
QJsonObject run(QString op,QString in,QString out,QStringList fields={},bool fail=false){
    QProcess p;p.start(QDir(QCoreApplication::applicationDirPath()).filePath("pp_image.exe"),
        QStringList{op,in,out}+fields);
    check(p.waitForFinished(30000),"planet worker timeout");
    if(fail){check(p.exitCode()!=0 && !QFileInfo::exists(out),"invalid input published a result");return {};}
    if(p.exitCode()!=0)throw std::runtime_error(p.readAllStandardError().toStdString());
    return QJsonDocument::fromJson(p.readAllStandardOutput()).object()["geometry"].toObject();
}
constexpr int side=97,center=48,radius=32;
sms::Image frame(double angle){
    sms::Image im(side,side,1,.02f);
    for(int y=0;y<side;++y)for(int x=0;x<side;++x){
        const double u=double(x-center)/radius,v=double(center-y)/radius,zz=1-u*u-v*v;
        if(zz<=0)continue;
        const double lon=std::atan2(u,std::sqrt(zz)),lat=std::asin(v);
        im.at(x,y)=float(.28+.56*std::exp(-50*(lon-angle)*(lon-angle)-30*lat*lat)+.07*std::cos(6*lat));
    }
    return im;
}
double error(const sms::Image& a,const sms::Image& b,int ch=0){
    double sum=0;int n=0;for(int y=0;y<side;++y)for(int x=0;x<side;++x)
        if(std::hypot(x-center,y-center)<radius*.74){sum+=std::abs(a.at(x,y,ch)-b.at(x,y));++n;}
    return sum/n;
}
void writeSer(const QString& path,const std::vector<sms::Image>& frames,std::vector<int> seconds){
    sms::SerInfo info;info.w=info.h=side;info.color=0;info.bits=16;info.frames=uint32_t(frames.size());info.utcTicks=638950000000000000ull;
    auto header=sms::serHeader(info);std::ofstream f(path.toStdWString(),std::ios::binary);f.write((const char*)header.data(),header.size());
    for(const auto& im:frames)for(float v:im.p){auto raw=uint16_t(std::lround(v*65535));f.put(char(raw));f.put(char(raw>>8));}
    for(auto s:seconds){const uint64_t stamp=info.utcTicks+uint64_t(s)*10000000ull;for(int b=0;b<8;++b)f.put(char(stamp>>(8*b)));}
    check(bool(f),"SER fixture");
}
}
int main(int argc,char** argv){
    QCoreApplication app(argc,argv);
    try{
        QTemporaryDir dir;check(dir.isValid(),"temporary directory");
        auto path=[&](QString file){return dir.filePath(file);};
        const double rate=2*sms::pi/(9.925*60.);const auto early=frame(-20*rate),mid=frame(0),late=frame(8*rate);
        for(const auto& data:std::vector<std::pair<QString,const sms::Image*>>{{"红",&early},{"绿",&mid},{"蓝",&late}})
            sms::writeFits(path(data.first+".fits").toStdWString(),*data.second);
        auto r=path("红.fits"),g=path("绿.fits"),b=path("蓝.fits");
        const QStringList geom{"cx","48","cy","48","radius","32"};
        auto result=[&](QString f){return sms::readImage(path(f).toStdWString());};
        auto measured=run("diskgrid",g,path("grid.fits"));
        check(std::abs(measured["cx"].toDouble()-48)<1 && std::abs(measured["equatorial_radius_px"].toDouble()-32)<2,"disk fit");
        check(QFileInfo::exists(path("grid.fits.geometry.json")),"measurement record");
        run("derotate",r,path("turned.fits"),geom+QStringList{"minutes","20"});
        auto turned=result("turned.fits");check(error(turned,mid)<.0015 && error(turned,mid)<error(early,mid)*.12,"feature longitude after rotation");
        run("derotate",r,path("identity.fits"),geom);check(result("identity.fits").p==early.p,"zero rotation must preserve pixels");
        run("derotate-rgb",r,path("rgb.fits"),geom+QStringList{"green",g,"blue",b,"r-offset","20","b-offset","-8"});
        auto rgb=result("rgb.fits");check(rgb.c==3 && error(rgb,mid,0)<.0015 && error(rgb,mid,1)==0 && error(rgb,mid,2)<.0015,"RGB time alignment");
        run("derotate-rgb",r,path("bad-rgb.fits"),geom+QStringList{"green",g},true);
        run("diskmap",g,path("map.fits"),geom+QStringList{"map-width","360","meridian","180"});
        auto map=result("map.fits");check(map.w==360&&map.h==180 && map.at(179,89)>.86 && map.at(0,89)==0,"map longitude / far hemisphere");
        run("diskmap",r,path("east.fits"),geom+QStringList{"map-width","360","meridian","180","lon-direction","向右"});
        run("diskmap",r,path("west.fits"),geom+QStringList{"map-width","360","meridian","180","lon-direction","向左"});
        auto east=result("east.fits"),west=result("west.fits");
        check(east.at(167,89)>.87 && west.at(192,89)>.87 && west.at(167,89)<.5,"map handedness on an off-meridian spot");
        run("diskmap",g,path("polar-map.fits"),geom+QStringList{"map-width","360","latitude","90","pa","90","ratio",".8"});
        auto polar=result("polar-map.fits");check(polar.at(160,0)>.8 && polar.at(160,179)==0,"polar view visibility");
        auto ser=path("时间.ser");writeSer(ser,{early,mid,late},{0,1200,1680});
        run("extract-frame",ser,path("one.fits"),{"number","2"});
        sms::SerReader original(ser.toStdWString());
        check(result("one.fits").p==original.frame(1).p,"extract retained original float samples");
        QFile fits(path("one.fits"));check(fits.open(QIODevice::ReadOnly),"extracted FITS header");
        auto header=fits.read(2880);
        auto expectedUtc=QDateTime::fromMSecsSinceEpoch(qint64(original.timestamp(1)/10000)-62135596800000LL,Qt::UTC);
        check(header.contains("DATE-OBS")&&header.contains(expectedUtc.toString("yyyy-MM-dd'T'HH:mm:ss").toLatin1())&&header.contains("TIMESYS"),"extracted UTC");
        run("extract-frame",ser,path("outside.fits"),{"number","4"},true);
        auto stats=run("derotate-stack",ser,path("stack.fits"),geom);
        check(stats["time_source"]=="SER UTC" && stats["reference_frame_zero_based"]==1 && error(result("stack.fits"),mid)<.001,"unequal SER timestamps / reference");
        const auto timed=path("time-FITS");QDir().mkpath(timed);
        auto band=[&](int frame){return QDir(timed).filePath(QString("%1.fits").arg(frame));};
        for(int i=0;i<3;++i)run("extract-frame",ser,band(i),{"number",QString::number(i+1)});
        auto fs=run("derotate-stack",timed,path("fits-stack.fits"),geom);
        check(fs["time_source"]=="FITS UTC" && fs["reference_utc_ticks"]==stats["reference_utc_ticks"] &&
              result("fits-stack.fits").p==result("stack.fits").p,"nonuniform FITS stack matches SER");
        auto rgbFromFits=run("derotate-rgb",band(0),path("fits-rgb.fits"),geom+
            QStringList{"green",band(1),"blue",band(2),"rgb-time","读取三幅 FITS 的 UTC"});
        const auto greenTime=sms::readObservation(band(1).toStdWString()).ticks;
        check(rgbFromFits["red_offset_minutes"]==20 && rgbFromFits["blue_offset_minutes"]==-8 &&
            sms::readObservation(path("fits-rgb.fits").toStdWString()).ticks==greenTime,"independent FITS RGB exposure times");
        run("stretch",band(1),path("timed-stretch.fits"));
        check(sms::readObservation(path("timed-stretch.fits").toStdWString()).ticks==greenTime,"single-image process lost UTC");
        run("derotate",band(0),path("timed-rotate.fits"),geom+QStringList{"minutes","20"});
        check(sms::readObservation(path("timed-rotate.fits").toStdWString()).ticks==greenTime,"rotated time did not advance");
        const auto start=sms::observationFromCards({{"DATE-OBS","'2024-02-29'"},{"TIME-OBS","'23:59:59.1234567'"},{"EXPTIME","2"}},{});
        check(sms::utcString(start.ticks)=="2024-03-01T00:00:00.1234567","FITS exposure midpoint across day boundary");
        check(!sms::observationFromCards({{"DATE-OBS","'2024-02-29T00:12:00'"},{"TIMESYS","'TT      '"}},{}).ticks,"TT treated as UTC");
        check(!sms::observationFromCards({{"DATE-OBS","'2023-02-29T00:12:00'"}},{}).ticks,"invalid calendar date");
        check(!sms::observationFromCards({{"DATE-OBS","'2026-01-02'"}},{}).ticks,"date only treated as measured midnight");
        const auto offset=sms::observationFromCards({{"DATE-OBS","'2026-09-09T14:22:29.016+08:00'"}},{});
        check(sms::utcString(offset.ticks)=="2026-09-09T06:22:29.0160000","explicit-offset FITS from capture archive");
        writeSer(path("sparse.ser"),{early,early,mid,mid,late,late},{0,1,1200,1201,1680,1681});
        auto subset=run("derotate-stack",path("sparse.ser"),path("subset.fits"),geom+QStringList{"first","1","last","5","step","2"});
        check(subset["reference_frame_zero_based"]==3 && subset["frames"]==3 && subset["source_frames"]==6 && result("subset.fits").p==result("stack.fits").p,"sparse times and selected frames");
        run("derotate-stack",ser,path("only-one.fits"),geom+QStringList{"first","2"},true);
        writeSer(path("bad.ser"),{early,mid,late},{0,1200,600});run("derotate-stack",path("bad.ser"),path("bad.fits"),geom,true);
        writeSer(path("untimed.ser"),{early,mid,late},{});
        run("derotate-stack",path("untimed.ser"),path("missing-time.fits"),geom,true);
        auto fallback=run("derotate-stack",path("untimed.ser"),path("interval.fits"),geom+QStringList{"interval","120"});
        check(fallback["time_source"]=="user interval" && fallback["interval_seconds"].toDouble()==120,"explicit frame cadence");
        sms::Image blank(side,side);sms::writeFits(path("blank.fits").toStdWString(),blank);run("diskgrid",path("blank.fits"),path("bad-grid.fits"),{},true);
        run("autostf",path("blank.fits"),path("flat-stretch.fits"));check(result("flat-stretch.fits").p==blank.p,"uniform background");
        run("autostf",g,path("unmixed.fits"),{"blend","0"});check(result("unmixed.fits").p==mid.p,"zero stretch strength");
        run("extract-channel",g,path("bad-channel.fits"),{"channel","红"},true);
        std::cout<<"Auto limb, identity, signed rotation, independent RGB exposures, map orientation, nonuniform SER and invalid inputs passed.\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
