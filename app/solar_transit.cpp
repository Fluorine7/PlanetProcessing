#include "solar_transit.h"
#include "core.h"
#include "sequence.h"
#include "work_progress.h"
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QPointF>
#include <QRect>
#include <QSaveFile>

namespace {
struct Hit {int frame=0;QPointF p;double contrast=0;int area=0;};
using Track=QVector<Hit>;

float median(std::vector<float>& samples){
    const auto half=samples.begin()+samples.size()/2;
    std::nth_element(samples.begin(),half,samples.end());
    return *half;
}

float brightness(const sms::Image& frame){
    std::vector<float> sample;
    sample.reserve(frame.p.size()/19+1);
    for(size_t i=0;i<frame.p.size();i+=19)sample.push_back(frame.p[i]);
    return median(sample);
}

QVector<Hit> detections(const sms::Image& image,const sms::Image& background,const sms::Image& noise,
                        int frame,double threshold,int minArea,double maxFraction,double sigma,sms::Shift shift,float gain){
    const int w=image.w,h=image.h;
    std::vector<float> values(image.p.size());
    const int dx=int(std::floor(-shift.x)),dy=int(std::floor(-shift.y));
    const float fx=-shift.x-dx,fy=-shift.y-dy;
    const int left=std::max(3,2-dx),right=std::min(w-3,w-2-dx);
    const int top=std::max(3,2-dy),bottom=std::min(h-3,h-2-dy);
    #pragma omp parallel for if(w*h>250000) schedule(static)
    for(int y=top;y<bottom;++y){
        const auto* upper=image.p.data()+size_t(y+dy)*w;
        const auto* lower=upper+w;
        for(int x=left;x<right;++x){
            const auto k=size_t(y)*w+x;
            const float b=background.p[k];
            if(b<.025f)continue;
            const int i=x+dx;
            const float a=upper[i]+(upper[i+1]-upper[i])*fx,c=lower[i]+(lower[i+1]-lower[i])*fx;
            const float drop=b-(a+(c-a)*fy)*gain;
            if(drop>std::max({float(threshold*b),float(sigma*noise.p[k]),.006f}))values[k]=drop/b;
        }
    }
    std::vector<int> stack;
    QVector<Hit> found;
    const int areaLimit=int(w*h*maxFraction);
    for(int y=3;y<h-3;++y)for(int x=3;x<w-3;++x){
        const auto start=y*w+x;
        if(values[start]==0)continue;
        double sum=0,sx=0,sy=0,maximum=0;
        int area=0;
        auto insert=[&](int k){
            const auto value=values[k];
            if(value==0)return;
            values[k]=0;stack.push_back(k);
            sum+=value;maximum=std::max(maximum,double(value));
            sx+=(k%w)*value;sy+=(k/w)*value;++area;
        };
        insert(start);
        while(!stack.empty()){
            const auto p=stack.back();stack.pop_back();
            for(int dy=-1;dy<=1;++dy)for(int dx=-1;dx<=1;++dx)insert(p+dy*w+dx);
        }
        if(area>=minArea&&area<=areaLimit&&sum/area>=threshold*1.15&&maximum>=threshold*1.30)
            found.append({frame,{sx/sum,sy/sum},sum/area,area});
    }
    std::sort(found.begin(),found.end(),[](const Hit& a,const Hit& b){return a.contrast*std::sqrt(a.area)>b.contrast*std::sqrt(b.area);});
    if(found.size()>14)found.resize(14);
    return found;
}

double norm(QPointF p){return std::hypot(p.x(),p.y());}
bool moving(const Track& track,int frames,double motion,bool validated){
    if(track.size()<frames)return false;
    const QPointF displacement=track.last().p-track.first().p;
    const auto net=norm(displacement);
    if(net<motion)return false;
    const auto direction=displacement/net;
    double length=0,error=0,contrast=0,area=0;
    int forward=0;
    for(const auto& hit:track){contrast+=hit.contrast;area+=hit.area;}
    contrast/=track.size();area/=track.size();
    if(validated&&((contrast<.26&&track.size()<7)||net/std::sqrt(area)<(track.size()<=4?1.3:.85)))return false;
    for(qsizetype i=1;i<track.size();++i){
        const auto step=track[i].p-track[i-1].p;
        if(QPointF::dotProduct(step,direction)>.25)++forward;
        length+=norm(step);
        const auto centered=track[i].p-track.first().p;
        error+=std::abs(centered.x()*direction.y()-centered.y()*direction.x());
    }
    const double duration=track.last().frame-track.first().frame+1;
    return net>=length*(validated?.75:.66)&&forward>=int((track.size()-1)*.65+.99)&&
           (!validated||track.size()>=duration*.60)&&error/track.size()<std::max(3.0,net*(validated?.10:.14));
}

bool samePath(const Track& a,const Track& b){
    const auto va=a.last().p-a.first().p,vb=b.last().p-b.first().p;
    const double alignment=QPointF::dotProduct(va,vb)/(norm(va)*norm(vb));
    if(alignment<.30)return false;
    const auto left=std::max(a.first().frame,b.first().frame),right=std::min(a.last().frame,b.last().frame);
    if(right+2<left)return false;
    const double time=(left+right)/2.;
    const auto pos=[&](const Track& t,QPointF v){return t.first().p+v*(time-t.first().frame)/(t.last().frame-t.first().frame);};
    const auto scale=std::max({6.,std::sqrt(double(a.first().area)),std::sqrt(double(b.first().area)),
                              std::sqrt(double(a.last().area)),std::sqrt(double(b.last().area))});
    const bool overlapping=right>=left;
    return (alignment>=.65||overlapping)&&norm(pos(a,va)-pos(b,vb))<
        (overlapping?std::max(38.,4.3*scale):std::max(19.,3.2*scale));
}

void save(const QString& path,const QJsonObject& data){
    QSaveFile file(path);
    const auto bytes=QJsonDocument(data).toJson(QJsonDocument::Compact);
    if(!file.open(QIODevice::WriteOnly)||file.write(bytes)!=bytes.size()||!file.commit())
        throw std::runtime_error(file.errorString().toStdString());
}
}

QJsonObject searchSolarTransits(const QString& input,const QString& output,const Params& p){
    sms::SerReader source(input.toStdWString());
    if(source.info.frames<3||source.info.frames>INT_MAX)throw std::runtime_error("凌日搜索需要 3 帧以上的录像或序列");
    const int first=int(number(p,"first",0,0,source.info.frames-1));
    const int lastArg=int(number(p,"last",-1,-1,source.info.frames-1));
    const int last=lastArg<0?int(source.info.frames)-1:lastArg, count=last-first+1;
    const int trackFrames=int(number(p,"track-frames",3,3,60));
    if(count<trackFrames)throw std::runtime_error("搜索范围短于最少跟踪帧数");
    const int samples=std::min(count,int(number(p,"background-frames",25,5,51)));
    const int resolution=int(number(p,"resolution",768,160,1280));
    const double scale=std::min(1.,double(resolution)/std::max(source.info.w,source.info.h));
    const int w=std::max(1,qRound(source.info.w*scale)),h=std::max(1,qRound(source.info.h*scale));
    if(w<12||h<12)throw std::runtime_error("素材尺寸太小");
    const double threshold=number(p,"darkening",10,1,80)*.01;
    const int minArea=int(number(p,"min-area",8,2,2000));
    const double maxFraction=number(p,"max-area",8,.1,35)*.01;
    const double sigma=number(p,"noise-sigma",5,1,15);
    const double motion=number(p,"motion",8,1,100);
    const double link=number(p,"link",55,4,200);
    const int gap=int(number(p,"gap",2,0,8))+1;
    const bool stabilize=p.value("registration","1")=="1";
    const bool validated=p.value("filter","validated")=="validated";
    auto load=[&](int f){
        auto image=source.info.format=="SER"?source.sampledFrame(f,w,h):source.frame(f);
        image=sms::gray(std::move(image));
        if(image.w!=w||image.h!=h)image=sms::resize(image,w,h);
        return sms::blur(image,.65f);
    };
    auto seed=load(first+(count-1)/2);
    const float referenceBrightness=std::max(.01f,brightness(seed));
    const auto registration=stabilize?std::make_unique<sms::GlobalRegistration>(seed,176):nullptr;
    auto align=[&](const sms::Image& frame){
        auto shift=registration?registration->match(frame):sms::Shift{};
        if(!std::isfinite(shift.x)||!std::isfinite(shift.y)||std::hypot(shift.x,shift.y)>std::min(w,h)*.09)shift={};
        return shift;
    };
    auto gain=[&](const sms::Image& frame){return std::clamp(referenceBrightness/std::max(.01f,brightness(frame)),.75f,1.33f);};
    QVector<sms::Image> backgrounds;backgrounds.reserve(samples);
    for(int i=0;i<samples;++i){
        auto frame=load(first+int(qint64(i)*(count-1)/(samples-1)));
        const auto g=gain(frame);
        const auto shift=align(frame);
        if(std::abs(shift.x)>.01||std::abs(shift.y)>.01)frame=sms::translate(frame,shift);
        for(auto& v:frame.p)v*=g;
        backgrounds.append(std::move(frame));
        pp::workProgress("生成太阳背景",i+1,samples);
    }
    sms::Image background(w,h),noise(w,h);
    #pragma omp parallel
    {
        std::vector<float> values(samples);
        #pragma omp for schedule(static)
        for(int y=0;y<h;++y)for(int x=0;x<w;++x){
            for(int i=0;i<samples;++i)values[i]=backgrounds.at(i).at(x,y);
            const auto m=median(values);
            for(auto& v:values)v=std::abs(v-m);
            background.at(x,y)=m;noise.at(x,y)=std::max(.001f,1.4826f*median(values));
        }
    }
    backgrounds.clear();
    QVector<Track> active,finished;
    auto expire=[&](int frame){
        for(int i=int(active.size())-1;i>=0;--i)if(frame-active[i].last().frame>gap){
            if(moving(active[i],trackFrames,motion,validated))finished.append(active[i]);
            active.removeAt(i);
        }
    };
    for(int f=first;f<=last;++f){
        expire(f);
        const auto frame=load(f);
        const auto shift=align(frame);
        auto blobs=detections(frame,background,noise,f,threshold,minArea,maxFraction,sigma,shift,gain(frame));
        struct Match {int track,blob;double distance;};
        QVector<Match> matches;
        for(int i=0;i<active.size();++i){
            const auto& t=active[i];
            const int elapsed=f-t.last().frame;
            QPointF expected=t.last().p;
            if(t.size()>=2){
                const auto& prev=t[t.size()-2];
                expected+=(t.last().p-prev.p)*double(elapsed)/(t.last().frame-prev.frame);
            }
            for(int j=0;j<blobs.size();++j){
                const auto distance=norm(blobs[j].p-expected);
                const auto ratio=double(blobs[j].area)/t.last().area;
                const auto tolerance=(t.size()>=2?std::max(6.,link*.34):link)*elapsed;
                if(distance<=tolerance&&ratio>.12&&ratio<8)
                    matches.append({i,j,distance+tolerance*.18*std::abs(std::log(ratio))});
            }
        }
        std::sort(matches.begin(),matches.end(),[](const Match& a,const Match& b){return a.distance<b.distance;});
        QVector<bool> usedTrack(active.size()),usedBlob(blobs.size());
        for(const auto& m:matches)if(!usedTrack[m.track]&&!usedBlob[m.blob]){
            active[m.track].append(blobs[m.blob]);usedTrack[m.track]=usedBlob[m.blob]=true;
        }
        for(int j=0;j<blobs.size();++j)if(!usedBlob[j])active.append(Track{blobs[j]});
        if(pp::progressSample(f-first+1,count))pp::workProgress("搜索凌日轨迹",f-first+1,count);
    }
    for(const auto& t:active)if(moving(t,trackFrames,motion,validated))finished.append(t);
    std::sort(finished.begin(),finished.end(),[](const auto& a,const auto& b){return a.first().frame<b.first().frame;});
    QJsonArray events;
    auto utc=[&](int f){return source.info.hasTimestamps?QString::fromStdString(sms::utcString(source.timestamp(f))):QString{};};
    const int padding=int(number(p,"padding",5,0,500));
    std::vector<bool> consumed(finished.size());
    for(int i=0;i<finished.size();++i){
        if(consumed[i])continue;
        const auto& t=finished[i];
        QVector<int> group{i};
        int finish=t.last().frame;
        for(int j=i+1;j<finished.size()&&finished[j].first().frame<=finish+2;++j){
            if(consumed[j])continue;
            const auto& other=finished[j];
            if(!std::any_of(group.cbegin(),group.cend(),[&](int k){return samePath(finished[k],other);}))continue;
            consumed[j]=true;group.append(j);finish=std::max(finish,other.last().frame);
        }
        QMap<int,Hit> centers;
        auto score=[](const Hit& h){return h.contrast*std::sqrt(h.area);};
        for(int j:group)for(const auto& hit:finished[j]){
            auto old=centers.constFind(hit.frame);
            if(old==centers.cend()||score(hit)>score(*old))centers.insert(hit.frame,hit);
        }
        const auto peak=*std::max_element(centers.cbegin(),centers.cend(),[&](const auto& a,const auto& b){return score(a)<score(b);});
        const int begin=centers.firstKey(),end=centers.lastKey();
        events.append(QJsonObject{{"first",begin},{"peak",peak.frame},{"last",end},
            {"clip_first",std::max(0,begin-padding)},{"clip_last",qint64(std::min(qint64(source.info.frames)-1,qint64(end)+padding))},
            {"first_utc",utc(begin)},{"peak_utc",utc(peak.frame)},{"last_utc",utc(end)},
            {"contrast",peak.contrast},{"detections",int(centers.size())},{"x",peak.p.x()*source.info.w/w},{"y",peak.p.y()*source.info.h/h},
            {"motion",norm(centers.last().p-centers.first().p)/scale}});
    }
    save(output,{{"format","planetprocessing.solar-transits/1"},{"source",QFileInfo(input).absoluteFilePath()},
        {"source_stamp",QString::number(source.info.sourceStamp)},{"frames",qint64(source.info.frames)},
        {"first",first},{"last",last},{"events",events}});
    return {{"record",output},{"events",events.size()}};
}

QJsonObject exportSolarTransit(const QString& input,const QString& output,const Params& p){
    sms::SerReader source(input.toStdWString());
    if(!p.contains("source-stamp")||p.value("source-stamp").toULongLong()!=source.info.sourceStamp)
        throw std::runtime_error("原素材已发生变化，请重新搜索");
    const int first=int(number(p,"first",0,0,source.info.frames-1));
    const int last=int(number(p,"last",first,first,source.info.frames-1));
    std::vector<uint32_t> frames;
    frames.reserve(last-first+1);
    for(int i=first;i<=last;++i)frames.push_back(uint32_t(i));
    source.exportSer(output.toStdWString(),frames,nullptr,true,[](size_t done,size_t total){
        if(pp::progressSample(done,total))pp::workProgress("导出凌日片段",done,total);
    });
    return {{"file",output},{"frames",qint64(frames.size())}};
}
