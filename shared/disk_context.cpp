#include "disk_context.h"
#include "image_geometry.h"
#include "core.h"
#include "sequence.h"
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QTransform>
#include <cmath>

namespace {
QJsonObject read(const QString& path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly)||file.size()>64*1024*1024)return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}
QSize dimensions(const QJsonObject& r){return {r["width"].toInt(),r["height"].toInt()};}
QSize rasterSize(const QString& path){
    try{const auto info=sms::inspectRaster(path.toStdWString());return {info.w,info.h};}
    catch(const std::exception&){return {};}
}
QJsonObject context(const QString& path,QSize size,const QStringList& measurements,int depth){
    if(path.isEmpty()||size.isEmpty()||depth>32)return {};
    const QFileInfo image(path);
    if(!image.isFile())return {};
    auto job=read(image.dir().filePath("process.json"));
    const bool produced=QFileInfo(job["output"].toString())==image;
    QStringList records{path+".geometry.json"};records.append(measurements);
    QJsonObject measured;
    for(const auto& name:records){
        auto candidate=read(name);
        if(candidate["format"]!="planetprocessing-disk-calibration/1"||dimensions(candidate)!=size)continue;
        const bool same=QFileInfo(candidate["source"].toString())==image;
        const bool overlay=produced&&job["tool"]=="disk-calibration"&&job["input"]==candidate["source"]&&name==path+".geometry.json";
        if(!same&&!overlay)continue;
        measured=candidate;measured["record_path"]=name;
        if(measured["pole_angle_deg"].isDouble()&&measured["north_clockwise_deg"].isDouble()&&measured["mirrored"].isBool())
            measured["sky_north"]=std::remainder(measured["north_clockwise_deg"].toDouble()+
                (measured["mirrored"].toBool()?-1:1)*measured["pole_angle_deg"].toDouble(),360.);
        break;
    }
    auto pick=[&](QJsonObject previous){
        if(measured.isEmpty())return previous;
        if(previous["protect_limb"].toBool())measured["protect_limb"]=true;
        return measured;
    };
    auto r=read(diskContextSidecar(path));
    if(r["format"]=="planetprocessing-disk-context/1"&&r["image"]==image.fileName()&&dimensions(r)==size&&
        (r["image_path"]==image.absoluteFilePath()||produced))return pick(r);
    if(image.fileName().startsWith("frame-")&&sms::isFitsPath(path.toStdWString())){
        const auto sidecar=image.dir().filePath("derotation.json");
        const auto report=read(sidecar);
        const auto frames=report["frames"].toArray();
        const int number=image.completeBaseName().mid(6).toInt();
        if((report["format"]=="planetprocessing-planet-windows/1"||report["format"]=="planetprocessing-jupiter-windows/1")&&
            number>0&&number<=frames.size()&&frames[number-1].toObject()["file"]==image.fileName()){
            const auto calibrations=report["calibrations"].toArray();
            const int ref=frames.first().toObject()["reference_frame"].toInt();
            if(ref>0&&ref<=calibrations.size()){
                r=calibrations[ref-1].toObject();
                if(dimensions(r)==size){
                    if(report["north_up"].toBool())r["north_clockwise_deg"]=0;
                    const int instant=frames[number-1].toObject()["reference_frame"].toInt()-1;
                    if(instant>=0&&instant<calibrations.size()){
                        const auto epoch=calibrations[instant].toObject();const auto pole=epoch["pole_angle_deg"];
                        if(pole.isDouble()&&report["mirrored"].isBool()){
                            r["mirrored"]=report["mirrored"];r["sky_north"]=std::remainder(r["north_clockwise_deg"].toDouble()+
                                (r["mirrored"].toBool()?-1:1)*pole.toDouble(),360.);
                        }
                    }
                    r["record_path"]=sidecar;r["protect_limb"]=true;return pick(r);
                }
            }
        }
    }
    if(!measured.isEmpty())return measured;
    if(produced){
        const auto input=job["input"].toString();
        if(input!=path&&sms::isImagePath(input.toStdWString())){
            auto parent=context(input,rasterSize(input),measurements,depth+1);
            return mapDiskContext(parent,job["tool"].toString(),job["parameters"].toObject().toVariantMap(),size);
        }
    }
    // Stacking may crop or extend the reference canvas. Only the measured sampling
    // survives local alignment. Do not transfer a frame's center or orientation.
    const auto report=read(image.dir().filePath(image.completeBaseName()+".json"));
    const auto reference=report["sampling_reference"].toString();
    const auto scale=report["output_pixels_per_input_pixel"].toDouble();
    if(dimensions(report)==size&&scale>0){
        QJsonObject ref;
        if(!reference.isEmpty()&&reference!=path)ref=context(reference,rasterSize(reference),measurements,depth+1);
        const auto capture=report["sampling_source"].toString();
        if(ref.isEmpty()&&!capture.isEmpty())for(const auto& measurement:measurements){
            auto candidate=read(measurement);const auto original=candidate["source"].toString();
            if(candidate["format"]!="planetprocessing-disk-calibration/1"||candidate["width"]!=report["sampling_width"]||
                candidate["height"]!=report["sampling_height"]||!QFileInfo(original).isFile())continue;
            const auto extraction=read(QFileInfo(original).dir().filePath("process.json"));
            if(extraction["tool"]=="extract-frame"&&extraction["output"]==original&&extraction["input"]==capture&&
                extraction["parameters"].toObject()["number"].toInt(1)==report["sampling_frame"].toInt()+1){
                ref=candidate;ref["record_path"]=measurement;break;
            }
        }
        if(ref["arcsec_per_px"].toDouble()>0)return {{"arcsec_per_px",ref["arcsec_per_px"].toDouble()/scale},
            {"width",size.width()},{"height",size.height()},{"record_path",ref["record_path"]}};
    }
    return {};
}
}
QString diskContextSidecar(const QString& path){return path+".disk-context.json";}
QJsonObject diskContext(const QString& path,QSize size,const QStringList& reports){return context(path,size,reports,0);}
QJsonObject mapDiskContext(QJsonObject r,const QString& op,const QVariantMap& p,QSize output){
    if(r.isEmpty()||op=="panel-psf"||op=="panel-spectrum")return {};
    const QSize input=dimensions(r);
    r["width"]=output.width();r["height"]=output.height();
    if(r.contains("invalidated_by"))return r;
    auto invalid=[&]()->QJsonObject{return {{"invalidated_by",op},{"protect_limb",r["protect_limb"]},{"record_path",r["record_path"]},
        {"width",output.width()},{"height",output.height()}};};
    if(input.isEmpty()||output.isEmpty())return invalid();
    if(preservesImageGeometry(op))return input==output?r:invalid();
    if(op=="pipp-orient"){
        r["width"]=input.width();r["height"]=input.height();auto shape=input;
        auto orient=[&](QString name,QSize size){r=mapDiskContext(r,"menu-orient",{{"orientation",name}},size);shape=size;};
        if(p.value("flip-x")=="启用")orient("水平镜像",shape);
        if(p.value("flip-y")=="启用")orient("垂直镜像",shape);
        const auto rotation=p.value("rotate","0°").toString();
        if(rotation=="90°"||rotation=="270°")orient(rotation=="90°"?"右转 90°":"左转 90°",shape.transposed());
        else if(rotation=="180°")orient("旋转 180°",shape);
        return shape==output?r:invalid();
    }
    QTransform t;
    if(op=="crop")t.translate(-p.value("crop-x").toInt(),-p.value("crop-y").toInt());
    else if(op=="panel-canvas")t.translate(p.value("left").toInt(),p.value("top").toInt());
    else if(op=="menu-orient"){
        const auto m=p.value("orientation","水平镜像").toString();
        if(m=="水平镜像"){t.translate(input.width()-1,0);t.scale(-1,1);}
        else if(m=="垂直镜像"){t.translate(0,input.height()-1);t.scale(1,-1);}
        else if(m=="旋转 180°"){t.translate(input.width()-1,input.height()-1);t.scale(-1,-1);}
        else if(m=="右转 90°"){t.translate(input.height()-1,0);t.rotate(90);}
        else if(m=="左转 90°"){t.translate(0,input.width()-1);t.rotate(-90);}
        else return invalid();
    }else if(op=="menu-rotate"||op=="menu-translate"){
        const auto center=QPointF(input.width()-1,input.height()-1)*.5;
        t.translate(center.x(),center.y());t.rotate(p.value("angle").toDouble());
        t.translate(p.value("x").toDouble()-center.x(),p.value("y").toDouble()-center.y());
    }else if(QStringList{"resize","menu-resize","panel-resample","panel-dimensions","pipp-resize","menu-bin","pipp-bin"}.contains(op)){
        const bool bin=op.endsWith("-bin");
        const double sx=bin?1./p.value("factor",2).toDouble():double(output.width())/input.width();
        const double sy=bin?sx:double(output.height())/input.height();
        t.translate(-.5,-.5);t.scale(sx,sy);t.translate(.5,.5);
    }else return invalid();
    const double rad=std::acos(-1.)/180;
    auto vector=[&](QPointF v){return t.map(v)-t.map(QPointF{});};
    auto north=[&](double angle){return vector({std::sin(angle*rad),-std::cos(angle*rad)});};
    const double sx=std::hypot(t.m11(),t.m12()),sy=std::hypot(t.m21(),t.m22());
    if(r.contains("arcsec_per_px")){
        if(std::abs(sx-sy)<1e-8)r["arcsec_per_px"]=r["arcsec_per_px"].toDouble()/sx;
        else r.remove("arcsec_per_px"); // A single angular scale cannot describe rectangular pixels.
    }
    if(r.contains("sky_north")){
        const auto v=north(r["sky_north"].toDouble());r["sky_north"]=std::atan2(v.x(),-v.y())/rad;
    }
    if(t.determinant()<0&&r["mirrored"].isBool())r["mirrored"]=!r["mirrored"].toBool();
    if(r.contains("cx")){
        const auto center=t.map(QPointF(r["cx"].toDouble(),r["cy"].toDouble()));
        r["cx"]=center.x();r["cy"]=center.y();
        const double angle=r["north_clockwise_deg"].toDouble()*rad;
        const auto a=vector(QPointF(std::cos(angle),std::sin(angle))*r["equatorial_radius_px"].toDouble());
        const auto b=north(angle/rad)*r["apparent_polar_radius_px"].toDouble();
        // Eigenvectors of the transformed ellipse covariance give its new axes.
        const double xx=a.x()*a.x()+b.x()*b.x(),yy=a.y()*a.y()+b.y()*b.y(),xy=a.x()*a.y()+b.x()*b.y();
        const double d=std::hypot(xx-yy,2*xy);
        r["equatorial_radius_px"]=std::sqrt((xx+yy+d)/2);
        r["apparent_polar_radius_px"]=std::sqrt(std::max(0.,(xx+yy-d)/2));
        auto direction=.5*std::atan2(2*xy,xx-yy);
        if(d<1.e-8)direction=std::atan2(b.x(),-b.y());
        else if(std::sin(direction)*b.x()-std::cos(direction)*b.y()<0)direction+=std::acos(-1.);
        r["north_clockwise_deg"]=std::remainder(direction/rad,360.);
    }
    return r;
}
void saveDiskContext(const QString& path,QJsonObject r){
    if(r.isEmpty())return;
    r["format"]="planetprocessing-disk-context/1";r["image"]=QFileInfo(path).fileName();r["image_path"]=QFileInfo(path).absoluteFilePath();
    QSaveFile f(diskContextSidecar(path));const auto bytes=QJsonDocument(r).toJson(QJsonDocument::Compact);
    if(!f.open(QIODevice::WriteOnly)||f.write(bytes)!=bytes.size()||!f.commit())
        throw std::runtime_error("无法保存输出图像的盘面定标上下文");
}
