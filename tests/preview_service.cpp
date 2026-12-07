#include "preview_pixels.h"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <chrono>
#include <iostream>

namespace {
void require(bool condition,const char* message) {
    if(!condition)throw std::runtime_error(message);
}

void near(double value,double expected,const char* message) {
    require(std::abs(value-expected)<1e-6,message);
}

void write(const QString& path,const QByteArray& bytes) {
    QFile file(path);
    require(file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size(),"Could not write test fixture");
}

QJsonObject object(const QByteArray& data) {
    const auto document=QJsonDocument::fromJson(data);
    require(document.isObject(),"Worker output is not a JSON object");
    return document.object();
}

QJsonObject runCli(const QString& exe,const QStringList& arguments) {
    QProcess worker;
    worker.start(exe,arguments);
    require(worker.waitForStarted(5000)&&worker.waitForFinished(10000),"Worker CLI did not finish");
    if(worker.exitStatus()!=QProcess::NormalExit||worker.exitCode()!=0)
        throw std::runtime_error(worker.readAllStandardError().toStdString());
    return object(worker.readAllStandardOutput());
}

class Service {
    QProcess worker;
public:
    explicit Service(const QString& exe) {
        worker.start(exe,{"--serve"});
        require(worker.waitForStarted(5000),"Couldn't start preview service");
    }

    ~Service() {
        if(worker.state()==QProcess::NotRunning)return;
        worker.kill();
        worker.waitForFinished(5000);
    }

    void send(const QJsonObject& request) {
        const auto line=QJsonDocument(request).toJson(QJsonDocument::Compact)+'\n';
        require(worker.write(line)==line.size()&&worker.waitForBytesWritten(5000),"Could not send preview request");
    }

    QByteArray line(QProcess::ProcessChannel channel=QProcess::StandardOutput) {
        worker.setCurrentReadChannel(channel);
        QElapsedTimer timer;
        timer.start();
        while(!worker.canReadLine()&&timer.elapsed()<10000){
            if(!worker.waitForReadyRead(int(10000-timer.elapsed())))break;
        }
        require(worker.canReadLine(),"Timed out waiting for a worker response");
        return worker.readLine();
    }

    QJsonObject receive() {
        return object(line());
    }

    QJsonObject call(const QJsonObject& request) {
        send(request);
        const auto result=receive();
        require(result["id"]==request["id"],"Request id was not echoed");
        if(!result["ok"].toBool())throw std::runtime_error(result["error"].toString().toStdString());
        return result;
    }

    void finish() {
        worker.closeWriteChannel();
        require(worker.waitForFinished(10000)&&worker.exitStatus()==QProcess::NormalExit&&worker.exitCode()==0,
                "Preview service did not exit cleanly on EOF");
    }
};

QImage raster(const QJsonObject& result) {
    require(result["format"]=="bmp","Unexpected preview encoding");
    const auto image=QImage::fromData(QByteArray::fromBase64(result["image_base64"].toString().toLatin1()));
    require(!image.isNull(),"The response did not contain a preview bitmap");
    return image;
}

void testBoxFilter() {
    sms::Image mono(3,2);
    mono.p={0,1,0, 0,1,0};
    const auto reduced=previewPixels(mono,{2,1});
    require(reduced.pixelColor(0,0)==QColor(85,85,85)&&reduced.pixelColor(1,0)==QColor(85,85,85),
            "Fractional box overlaps were not averaged");
    const auto stretched=previewPixels(mono,{3,2},{0,.25,1});
    require(stretched.pixelColor(1,0)==Qt::white&&mono.p[1]==1,"Display STF modified the float buffer");
    sms::Image rgb(2,2,3);
    rgb.p={0,.25,.5, 1,.25,.5, 1,.25,.5, 0,.25,.5};
    const auto mixed=previewPixels(rgb,{3,1});
    require(mixed.pixelColor(0,0)==QColor(128,64,128)&&mixed.pixelColor(2,0)==QColor(128,64,128),
            "Box averaging must preserve channel values when only one axis shrinks");
    require(previewPixels(rgb,{1,1},{0,.25,1}).pixelColor(0,0)==QColor(191,128,191),
            "STF must be applied after averaging");
}

sms::Image fixture() {
    sms::Image image(192,160,3);
    for(int y=0;y<image.h;++y)for(int x=0;x<image.w;++x){
        const float value=float((x*7+y*13)%161)/200;
        image.at(x,y,0)=value;
        image.at(x,y,1)=value/2;
        image.at(x,y,2)=.3f+value/3;
    }
    image.at(0,0,0)=-.25f;
    image.at(0,0,1)=.5f;
    image.at(0,0,2)=1.25f;
    return image;
}

sms::Observation fixtureHeader() {
    sms::Observation observation;
    observation.cards={
        "DATE-OBS= '2026-11-30T23:40:49'",
        "DATE-AVG= '2026-11-30T23:40:50'",
        "OBJECT  = 'Jupiter / Test' / quoted slash",
        "EXPTIME =           1.234D-02",
        "BAYERPAT= 'RGGB'",
        "COMMENT first duplicate",
        "COMMENT second duplicate",
        "HISTORY exact text keeps spaces",
        "XTEST   = 'application-defined'"
    };
    for(auto& card:observation.cards)card.resize(80,' ');
    return observation;
}

QJsonObject step(const QString& id,QJsonObject values={}) {
    return {{"id",id},{"values",values}};
}

void testService(const QString& exe,const QDir& directory) {
    const auto path=directory.filePath("月面样本.fits");
    const auto image=fixture();
    const auto header=fixtureHeader();
    sms::writeFits(path.toStdWString(),image,header);
    Service service(exe);

    const QJsonObject pixel{{"id","pixel"},{"op","inspect"},{"kind","pixel"},{"path",path},{"x",0},{"y",0}};
    const auto single=service.call(pixel);
    const auto linear=single["linear"].toObject(),adu=single["adu16"].toObject();
    near(linear["r"].toDouble(),-.25,"Float data below zero was clipped");
    near(linear["b"].toDouble(),1.25,"Float data above one was clipped");
    near(linear["l"].toDouble(),.2126*(-.25)+.7152*.5+.0722*1.25,"Incorrect linear luminance");
    require(adu["r"]==0&&adu["g"]==32768&&adu["b"]==65535,"Incorrect equivalent 16-bit ADU");
    auto neighborhood=pixel;
    neighborhood["id"]=12;
    neighborhood["radius"]=1;
    const auto average=service.call(neighborhood);
    require(average["source_cache_hit"].toBool()&&average["samples"]==4,"Clipped neighborhood should use four cached source samples");
    near(average["linear"].toObject()["r"].toDouble(),(-.25+.035+.065+.1)*.25,"Incorrect neighborhood mean");
    require(runCli(exe,{"inspect",path,"pixel","x","0","y","0"})["linear"]==single["linear"],"CLI inspect disagrees with service");

    const auto cards=service.call({{"id","header"},{"op","inspect"},{"kind","fits-header"},{"path",path}}).value("cards");
    require(cards.toArray().size()==16,"FITS primary header is missing cards");
    require(cards.toArray().last().toString().trimmed()=="END","Missing original FITS END card");
    for(qsizetype i=0;i<qsizetype(header.cards.size());++i)
        require(cards.toArray()[i+6]==QString::fromStdString(header.cards[i]),"FITS custom or duplicate card changed");
    require(runCli(exe,{"inspect",path,"fits-header"})["cards"]==cards,"CLI FITS header disagrees with service");

    const auto amount=.7;
    const auto blur=step("unsharp",{{"amount",amount}});
    QJsonObject request{{"id","preview"},{"op","preview"},{"path",path},{"native",true},
        {"steps",QJsonArray{step("convert"),blur}}};
    const auto first=service.call(request);
    require(first["reused_steps"]==0&&first["source_cache_hit"].toBool(),"Preview should start with source cache only");
    const auto bmp=directory.filePath("legacy.bmp");
    runCli(exe,{"preview",path,bmp,"native","1","effect","unsharp","amount",QString::number(amount)});
    const auto full=raster(first);
    require(full==QImage(bmp),"Service pixels disagree with legacy preview");

    request["steps"]=QJsonArray{step("convert"),step("unsharp",{{"amount",1.1}})};
    const auto changed=service.call(request);
    require(changed["reused_steps"]==1&&raster(changed)!=full,"Editing the final step did not reuse exactly the prefix");
    request["stf_midtones"]=.25;
    const auto transferred=service.call(request);
    require(transferred["reused_steps"]==2&&raster(transferred)!=raster(changed),"Display STF should reuse float steps");
    require(service.call(pixel)["linear"]==linear,"The preview changed source floats");
    request.remove("stf_midtones");
    request["stf_auto"]=true;
    const auto automatic=service.call(request);
    const auto shadows=automatic["stf_shadows"],midtones=automatic["stf_midtones"],highlights=automatic["stf_highlights"];
    require(automatic["reused_steps"]==2&&shadows.isDouble()&&midtones.isDouble()&&highlights.isDouble()&&
        shadows.toDouble()>=0&&shadows.toDouble()<highlights.toDouble()&&highlights.toDouble()<=1&&
        midtones.toDouble()>0&&midtones.toDouble()<1&&midtones.toDouble()!=.5,"Automatic STF did not return useful slider values");
    request.remove("stf_auto");
    request["stf_shadows"]=shadows;request["stf_midtones"]=midtones;request["stf_highlights"]=highlights;
    require(raster(service.call(request))==raster(automatic),"Automatic STF cannot be replayed from the returned sliders");
    request.remove("stf_shadows");request.remove("stf_midtones");request.remove("stf_highlights");

    request["steps"]=QJsonArray{step("convert"),blur};
    request["roi"]=QJsonArray{70,73,18,19};
    const auto roi=service.call(request);
    require(roi["reused_steps"]==0,"An ROI reused a full-frame filter snapshot");
    require(raster(roi)==full.copy(70,73,18,19),"The padded result did not crop back to the exact ROI");
    request["steps"]=QJsonArray{step("convert"),step("unsharp",{{"amount",1.1}})};
    require(service.call(request)["reused_steps"]==1,"Editing the final ROI step lost its tile prefix");
    request["roi"]=QJsonArray{71,73,18,19};
    require(service.call(request)["reused_steps"]==0,"Moving ROI reused a different tile");
    request["roi"]=QJsonArray{0,0,13,11};
    request["steps"]=QJsonArray{step("crop",{{"crop-x",2},{"crop-y",3},{"crop-width",40},{"crop-height",30}}),blur};
    const auto geometry=service.call(request);
    require(geometry["full_width"]==40&&geometry["full_height"]==30&&raster(geometry).size()==QSize(13,11),
            "Dimension-changing step must run before selecting ROI coordinates");
    request["roi"]=QJsonArray{39,29,2,2};
    service.send(request);
    const auto invalid=service.receive();
    require(invalid["id"]==request["id"]&&!invalid["ok"].toBool()&&invalid["error"].toString().contains("ROI"),
            "Out-of-bounds ROI did not return an identified error");

    const auto list=directory.filePath("sequence.smslist");
    const auto second=directory.filePath("second.fits");
    sms::Image replacement=image;
    replacement.at(0,0,0)=.875f;
    sms::writeFits(second.toStdWString(),replacement);
    write(list,QFileInfo(path).fileName().toUtf8()+'\n'+QFileInfo(second).fileName().toUtf8()+'\n');
    auto sequencePixel=pixel;
    sequencePixel["path"]=list;
    sequencePixel["frame"]=1;
    const auto secondFrame=service.call(sequencePixel);
    near(secondFrame["linear"].toObject()["r"].toDouble(),.875,"Wrong frame was selected");
    sequencePixel["frame"]=0;
    require(service.call(sequencePixel)["linear"]==linear,"Different sequence frames shared a cache entry");

    const auto stamp=sms::fs::last_write_time(path.toStdWString());
    require(QFile::remove(path),"Could not update the image fixture");
    sms::writeFits(path.toStdWString(),replacement,header);
    sms::fs::last_write_time(path.toStdWString(),stamp+std::chrono::seconds(2));
    const auto replaced=service.call(pixel);
    require(!replaced["source_cache_hit"].toBool(),"An edited file reused stale float data");
    near(replaced["linear"].toObject()["r"].toDouble(),.875,"Updated source pixel was not read");
    require(!service.call(sequencePixel)["source_cache_hit"].toBool(),"Sequence cache missed an edit to a member file");

    const auto mosaic=directory.filePath("bayer.fits"),mosaicList=directory.filePath("bayer.smslist");
    sms::Image cfa(16,12,1);
    for(int y=0;y<cfa.h;++y)for(int x=0;x<cfa.w;++x)cfa.at(x,y)=(x%2==y%2)?.5f:.25f;
    sms::writeFits(mosaic.toStdWString(),cfa,header);
    write(mosaicList,"bayer.fits\n");
    QJsonObject sharing{{"id","mosaic"},{"op","preview"},{"path",mosaicList}};
    const auto color=service.call(sharing);
    sharing["raw_sequence"]=true;
    const auto raw=service.call(sharing);
    require(color["source_channels"]==1&&color["channels"]==3&&raw["source_channels"]==1&&raw["channels"]==1&&
        !raw["source_cache_hit"].toBool(),"Image document and demosaiced previews shared the wrong Bayer representation");
    require(service.call(sharing)["source_cache_hit"].toBool(),"Frame cache missed a repeated raw sequence preview");

    const auto script=directory.filePath("cancel.lua");
    write(script,"print('running preview')\nwhile true do end\n");
    service.send({{"id","running"},{"op","preview"},{"path",path},
        {"steps",QJsonArray{step("imppg-original",{{"preset",script}})}}});
    require(service.line(QProcess::StandardError).contains("running preview"),"The in-flight script was not started");
    service.send({{"id","cancel"},{"op","cancel"},{"target","running"}});
    const auto cancel=service.receive(),cancelled=service.receive();
    require(cancel["id"]=="cancel"&&cancel["ok"].toBool()&&cancel["cancelled"].toBool(),"Cancel was not acknowledged");
    require(cancelled["id"]=="running"&&!cancelled["ok"].toBool()&&cancelled["cancelled"].toBool(),
            "The cancelled request delivered stale data");
    require(service.call(pixel)["linear"]==replaced["linear"],"Cancelled request damaged the session");
    service.finish();
}
}

int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    try{
        const QTemporaryDir directory;
        require(directory.isValid()&&app.arguments().size()==2,"Preview test requires worker binary and scratch space");
        testBoxFilter();
        testService(app.arguments()[1],QDir(directory.path()));
        return 0;
    }catch(const std::exception& error){
        std::cerr<<error.what()<<'\n';
        return 1;
    }
}
