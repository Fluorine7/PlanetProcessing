#include "panel_filters.h"
#include "display_font.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPainter>
#include <QSet>

namespace {
QJsonObject readReport(const QString& path){
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly)||f.size()>16*1024*1024)throw std::runtime_error("请选择漂移记录，或将程序拖到已测量的结果图像");
    const auto obj=QJsonDocument::fromJson(f.readAll()).object();
    const auto kind=obj["kind"].toString();const auto rows=obj["rows"].toArray();
    if(obj["format"]!="planetprocessing-drift-1"||rows.isEmpty()||!QStringList{"pair","average","track"}.contains(kind))
        throw std::runtime_error("无效的漂移记录");
    double prior=-1;
    for(auto value:rows){
        const auto row=value.toObject();
        if(kind=="track"){
            if(!row["hours"].isDouble()||row["hours"].toDouble()<=prior||!row["unwrapped"].isDouble()||!row["fitted"].isDouble()||rows.size()<2)
                throw std::runtime_error("时间曲线缺少严格递增的时间、经度或拟合值");
            prior=row["hours"].toDouble();
        }else if(!row["latitude"].isDouble()||std::abs(row["latitude"].toDouble())>90||!row["degrees_per_day"].isDouble())
            throw std::runtime_error("漂移记录缺少有效的纬度或漂移值");
    }
    return obj;
}
// Both maps have the same central meridian system, and longitude increases
// with column index. Zero-valued sky and unsampled map margins have no coverage.
double correlation(const sms::Image& a,const sms::Image& b,int y0,int y1,int shift){
    double sx=0,sy=0,sxx=0,syy=0,sxy=0;int n=0;
    for(int y=y0;y<y1;y+=std::max(1,(y1-y0)/8))for(int x=0;x<a.w;x+=std::max(1,a.w/600)){
        const double u=a.at(x,y),v=b.at((x+shift+a.w)%a.w,y);
        if(u<=0||v<=0)continue;
        sx+=u;sy+=v;sxx+=u*u;syy+=v*v;sxy+=u*v;++n;
    }
    if(n<20)return -2;
    const double vx=sxx-sx*sx/n,vy=syy-sy*sy/n;
    if(vx<1e-14||vy<1e-14)return -2;
    return std::clamp((sxy-sx*sy/n)/std::sqrt(vx*vy),-1.,1.);
}
QJsonObject measure(const sms::Image& input,const Params& p,const sms::Observation& obs){
    sms::Observation laterObs;auto later=sms::readImage(p.value("second").toStdWString(),&laterObs);
    double hours=number(p,"hours",1,.00001,87600);
    if(p.value("time-mode","读取两幅 FITS 的 UTC")=="读取两幅 FITS 的 UTC"){
        if(!obs.ticks||laterObs.ticks<=obs.ticks)throw std::runtime_error("两图需要递增的观测 UTC；无时标的图像请填写已知间隔");
        hours=double(laterObs.ticks-obs.ticks)/36e9;
    }
    if(!obs.object.empty()&&!laterObs.object.empty()&&QString::fromStdString(obs.object).compare(QString::fromStdString(laterObs.object),Qt::CaseInsensitive))
        throw std::runtime_error("两幅图像的天体标识不同");
    auto early=sms::gray(input);later=sms::gray(std::move(later));QJsonArray geometry;
    if(p.value("projection")=="原始盘面"){
        auto project=[&](sms::Image image,int index){
            Params args=p;const auto prefix=QString("d%1-").arg(index);
            for(const QString key:{"meridian","cx","cy","radius","ratio","pa","latitude"})if(p.contains(prefix+key))args[key]=p[prefix+key];
            QJsonObject fitted;sms::Observation ignored;auto result=planetImage(std::move(image),"diskmap",args,ignored,&fitted);
            geometry.append(fitted);return result;
        };
        early=project(std::move(early),1);later=project(std::move(later),2);
    }
    if(early.w!=later.w||early.h!=later.h||early.h!=early.w/2||early.w<32)throw std::runtime_error("请使用同一经度零点、经度向右递增、北朝上的相同尺寸 2:1 地图，或选择原始盘面投影");
    const int width=int(number(p,"band-deg",5,1,30));
    const int limit=std::clamp(int(std::ceil(number(p,"search",10,.1,90)*early.w/360)),1,early.w/4);
    const double minCorr=number(p,"corr",.6,0,1);
    QJsonArray rows;
    for(int north=90;north>-90;north-=width){
        const int south=std::max(-90,north-width);
        const int y0=int(std::round((90-north)*early.h/180.)),y1=int(std::round((90-south)*early.h/180.));
        if(y1<=y0)continue;
        std::vector<double> score(2*limit+1);
        for(int s=-limit;s<=limit;++s)score[s+limit]=correlation(early,later,y0,y1,s);
        const int best=int(std::max_element(score.begin(),score.end())-score.begin());
        if(best==0||best==2*limit||score[best]<minCorr)continue;
        bool tied=false;for(int j=0;j<int(score.size());++j)if(std::abs(j-best)>1&&score[j]>=score[best]-1e-7)tied=true;
        if(tied||score[best-1]<-1||score[best+1]<-1)continue;
        double shift=best-limit;
        const double curvature=score[best-1]+score[best+1]-2*score[best];
        if(curvature>=-1e-10)continue;
        shift+=std::clamp(.5*(score[best-1]-score[best+1])/curvature,-.5,.5);
        const double delta=shift*360/early.w;
        rows.append(QJsonObject{{"latitude",(north+south)/2.},{"delta_deg",delta},{"degrees_per_day",delta*24/hours},{"correlation",score[best]},{"count",1}});
    }
    if(rows.isEmpty())throw std::runtime_error("没有可测纬带。请检查共同覆盖、纹理、搜索范围和最低相关系数");
    return {{"format","planetprocessing-drift-1"},{"kind","pair"},{"system",p.value("system","III")},{"target",p.value("target","木星")},
        {"longitude_positive",p.value("longitude-positive")=="顺自转"?"prograde":p.value("longitude-positive")=="逆自转"?"retrograde":(p.value("target","木星")=="木星"&&QStringList{"I","II","III"}.contains(p.value("system","III")))?"retrograde":"unknown"},{"band_deg",width},{"hours",hours},{"first",p.value("source-file")},{"second",p.value("second")},{"geometry",geometry},{"rows",rows}};
}
QJsonObject average(const QJsonObject& first,const QString& extras){
    const auto list=QJsonDocument::fromJson(extras.toUtf8());
    if(!list.isArray()||list.array().isEmpty())throw std::runtime_error("请至少再选择一份独立图像对的漂移记录");
    QMap<double,QList<double>> bins;QSet<QString> pairs;QJsonArray sources;
    auto add=[&](const QJsonObject& report){
        if(report["kind"]!="pair"||report["target"]!=first["target"]||report["system"]!=first["system"]||report["band_deg"]!=first["band_deg"]||report["longitude_positive"]!=first["longitude_positive"])
            throw std::runtime_error("平均要求相同天体、经度系统和纬带宽度的图像对记录");
        const auto id=report["first"].toString()+"\n"+report["second"].toString();
        if(pairs.contains(id))throw std::runtime_error("重复的图像对不能重复计入平均");pairs.insert(id);
        sources.append(QJsonArray{report["first"],report["second"]});
        for(auto item:report["rows"].toArray()){
            auto row=item.toObject();
            if(!row["latitude"].isDouble()||!row["degrees_per_day"].isDouble())throw std::runtime_error("漂移记录缺少数值");
            bins[row["latitude"].toDouble()].append(row["degrees_per_day"].toDouble());
        }
    };
    add(first);for(auto file:list.array())add(readReport(file.toString()));QJsonArray rows;
    for(auto it=bins.cbegin();it!=bins.cend();++it){
        const auto& v=it.value();double mean=0;for(double x:v)mean+=x;mean/=v.size();
        double ss=0;for(double x:v)ss+=(x-mean)*(x-mean);
        rows.append(QJsonObject{{"latitude",it.key()},{"degrees_per_day",mean},{"count",v.size()},
            {"sd",v.size()>1?QJsonValue(std::sqrt(ss/(v.size()-1))):QJsonValue(QJsonValue::Null)}});
    }
    return {{"format","planetprocessing-drift-1"},{"kind","average"},{"target",first["target"]},{"system",first["system"]},
        {"longitude_positive",first["longitude_positive"]},{"band_deg",first["band_deg"]},{"sources",sources},{"rows",rows}};
}
QJsonObject track(const Params& p){
    const auto points=QJsonDocument::fromJson(p.value("track-points").toUtf8()).array();
    if(points.size()<2)throw std::runtime_error("请至少输入同一特征在两个时刻的实测经度");
    const bool continuous=p.value("wrap")=="使用输入的连续经度";
    QJsonArray rows;double lastTime=-1,lastLongitude=0,unwrapped=0,meanTime=0,meanLongitude=0;
    for(auto point:points){
        const auto v=point.toArray();
        if(v.size()!=2||!v[0].isDouble()||!v[1].isDouble())throw std::runtime_error("请输入数值时间和经度");
        const double time=v[0].toDouble(),lon=v[1].toDouble();
        if(time<0||time<=lastTime)throw std::runtime_error("测量时间必须从非负值开始并严格递增");
        if(!continuous&&(lon<0||lon>360))throw std::runtime_error("跨零模式需要 0–360° 的经度");
        const double step=std::remainder(lon-lastLongitude,360.);
        if(!continuous&&!rows.isEmpty()&&std::abs(step)==180)throw std::runtime_error("相邻点相差 180°，请指定连续经度以确定方向");
        unwrapped=continuous||rows.isEmpty()?lon:unwrapped+step;
        rows.append(QJsonObject{{"hours",time},{"longitude",lon},{"unwrapped",unwrapped}});
        lastTime=time;lastLongitude=lon;meanTime+=time;meanLongitude+=unwrapped;
    }
    meanTime/=rows.size();meanLongitude/=rows.size();double variance=0,cov=0;
    for(auto item:rows){auto row=item.toObject();double dt=row["hours"].toDouble()-meanTime;variance+=dt*dt;cov+=dt*(row["unwrapped"].toDouble()-meanLongitude);}
    const double rate=cov/variance,intercept=meanLongitude-rate*meanTime;
    for(qsizetype i=0;i<rows.size();++i){auto row=rows[i].toObject();row["fitted"]=intercept+rate*row["hours"].toDouble();row["residual"]=row["unwrapped"].toDouble()-row["fitted"].toDouble();rows[i]=row;}
    return {{"format","planetprocessing-drift-1"},{"kind","track"},{"target",p.value("target","木星")},{"system",p.value("system","III")},
        {"source",p.value("source-file")},{"wrap",continuous?"continuous":"shortest"},{"degrees_per_day",rate*24},{"rows",rows}};
}
sms::Image chart(const QJsonObject& data){
    QImage bitmap(800,460,QImage::Format_RGB32);bitmap.fill(Qt::white);QPainter painter(&bitmap);painter.setRenderHint(QPainter::Antialiasing);
    painter.setFont(displayFont(11));const QRectF graph(76,58,688,333);double lo=0,hi=0;
    const auto rows=data["rows"].toArray();
    const bool timing=data["kind"]=="track";
    const QString xKey=timing?"hours":"latitude",yKey=timing?"unwrapped":"degrees_per_day";
    const double xmin=timing?rows.first().toObject()["hours"].toDouble():-90,xmax=timing?rows.last().toObject()["hours"].toDouble():90;
    if(timing){lo=hi=rows.first().toObject()[yKey].toDouble();}
    for(auto item:rows){const auto row=item.toObject();const double d=row[yKey].toDouble(),sd=row["sd"].toDouble();lo=std::min(lo,d-sd);hi=std::max(hi,d+sd);
        if(timing){lo=std::min(lo,row["fitted"].toDouble());hi=std::max(hi,row["fitted"].toDouble());}}
    double margin=std::max(.01,(hi-lo)*.08);lo-=margin;hi+=margin;
    auto xp=[&](double x){return graph.left()+(x-xmin)*graph.width()/(xmax-xmin);};
    auto yp=[&](double d){return graph.bottom()-(d-lo)/(hi-lo)*graph.height();};
    const QString title=timing?QString("   连续经度（°）    拟合漂移 %1 °/日").arg(data["degrees_per_day"].toDouble(),0,'g',5):"   经度漂移（°/日）";
    painter.setPen(QColor("#233748"));painter.drawText(QRectF(20,10,760,36),Qt::AlignCenter,data["target"].toString()+" · "+data["system"].toString()+title);
    for(int i=0;i<=4;++i){double d=lo+(hi-lo)*i/4,y=yp(d);painter.setPen(QColor("#ccdae0"));painter.drawLine(QPointF(graph.left(),y),QPointF(graph.right(),y));
        painter.setPen(Qt::black);painter.drawText(QRectF(2,y-12,68,24),Qt::AlignRight|Qt::AlignVCenter,QString::number(d,'g',4));}
    painter.drawRect(graph);
    for(int i=0;i<=6;++i){const double x=xmin+(xmax-xmin)*i/6.;painter.drawText(QRectF(xp(x)-34,graph.bottom()+4,68,22),Qt::AlignCenter,QString::number(x,'g',5));}
    painter.drawText(QRectF(200,423,400,26),Qt::AlignCenter,timing?"距参考时刻（小时）":"纬度（°，北为正）");
    if(timing){painter.setPen(QPen(QColor("#b45b32"),1.5));painter.drawLine(QPointF(xp(xmin),yp(rows.first().toObject()["fitted"].toDouble())),QPointF(xp(xmax),yp(rows.last().toObject()["fitted"].toDouble())));}
    painter.setPen(QPen(QColor("#17648a"),2));painter.setBrush(QColor("#17648a"));
    for(auto item:rows){auto row=item.toObject();const double x=xp(row[xKey].toDouble()),v=row[yKey].toDouble(),sd=row["sd"].toDouble();
        if(sd>0)painter.drawLine(QPointF(x,yp(v-sd)),QPointF(x,yp(v+sd)));
        painter.drawEllipse(QPointF(x,yp(v)),3,3);}
    painter.end();sms::Image out(bitmap.width(),bitmap.height(),3);
    for(int y=0;y<out.h;++y){const auto* scan=reinterpret_cast<const QRgb*>(bitmap.constScanLine(y));for(int x=0;x<out.w;++x){
        out.at(x,y,0)=qRed(scan[x])/255.f;out.at(x,y,1)=qGreen(scan[x])/255.f;out.at(x,y,2)=qBlue(scan[x])/255.f;}}
    return out;
}
}
sms::Image driftMeasurement(sms::Image image,const QString& op,const Params& p,const sms::Observation& obs,QJsonObject* record){
    QJsonObject result;
    if(op=="drift-pair")result=measure(image,p,obs);
    else if(op=="drift-track")result=track(p);
    else{
        const QString path=p.value("report");
        if(path.isEmpty()&&p.contains("preview-drift"))result=QJsonDocument::fromJson(p["preview-drift"].toUtf8()).object();
        else result=readReport(path.isEmpty()?p.value("source-file")+".drift.json":path);
        if(op=="drift-average")result=average(result,p.value("more-records"));
    }
    if(record)*record=result;
    return op=="drift-chart"||op=="drift-track"?chart(result):std::move(image);
}
