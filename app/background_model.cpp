#include "background_model.h"
#include <QFile>
#include <QJsonArray>
#include <algorithm>
#include <array>
#include <cmath>

namespace {
struct Sample {
    int x,y,size;
    double dx,dy;
    std::array<double,3> level{};
};
struct Plane { double center=0, x=0, y=0, rms=0; };

double median(std::vector<float>& pixels){
    auto mid=pixels.begin()+pixels.size()/2;
    std::nth_element(pixels.begin(),mid,pixels.end());
    if(pixels.size()%2)return *mid;
    return (double(*mid)+*std::max_element(pixels.begin(),mid))/2;
}
std::vector<Sample> readSamples(const QString& path,const sms::Image& image){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))throw std::runtime_error("请选择背景取样 CSV 或在预览上选点");
    std::vector<Sample> samples;
    std::vector<float> pixels;
    while(!file.atEnd()){
        const auto row=file.readLine().trimmed();
        if(row.isEmpty()||row.startsWith('#'))continue;
        const auto cells=row.split(',');
        bool a=false,b=false,c=false;
        const int x=cells.value(0).toInt(&a),y=cells.value(1).toInt(&b),size=cells.value(2).toInt(&c);
        if(cells.size()!=3||!a||!b||!c||size<8||size>1024||x<size/2||y<size/2||
            x>image.w-(size-size/2)||y>image.h-(size-size/2))
            throw std::runtime_error("背景取样坐标或方框尺寸超出图像范围");
        const int left=x-size/2,top=y-size/2;
        Sample s{x,y,size,left+(size-1)*.5-(image.w-1)*.5,top+(size-1)*.5-(image.h-1)*.5};
        for(int channel=0;channel<image.c;++channel){
            pixels.clear();pixels.reserve(size_t(size)*size);
            for(int j=top;j<top+size;++j)for(int i=left;i<left+size;++i){
                const auto v=image.at(i,j,channel);
                if(std::isfinite(v))pixels.push_back(v);
            }
            if(pixels.empty())throw std::runtime_error("背景取样框内缺少有效像素");
            s.level[channel]=median(pixels);
        }
        samples.push_back(s);
    }
    if(samples.size()<3)throw std::runtime_error("请在天空背景上取至少三个分散的样点");
    return samples;
}
Plane fit(const std::vector<Sample>& samples,int channel){
    double mx=0,my=0,mz=0;
    for(const auto& s:samples){mx+=s.dx;my+=s.dy;mz+=s.level[channel];}
    const auto count=double(samples.size());mx/=count;my/=count;mz/=count;
    double xx=0,xy=0,yy=0,xz=0,yz=0;
    for(const auto& s:samples){
        const double x=s.dx-mx,y=s.dy-my,z=s.level[channel]-mz;
        xx+=x*x;xy+=x*y;yy+=y*y;xz+=x*z;yz+=y*z;
    }
    const double determinant=xx*yy-xy*xy;
    if(determinant<=1e-10*(xx+yy)*(xx+yy))throw std::runtime_error("背景样点排列过近或共线，请在画面不同方向取样");
    Plane result;
    result.x=(yy*xz-xy*yz)/determinant;result.y=(xx*yz-xy*xz)/determinant;
    result.center=mz-result.x*mx-result.y*my;
    for(const auto& s:samples){
        const double residual=s.level[channel]-(result.center+result.x*s.dx+result.y*s.dy);
        result.rms+=residual*residual;
    }
    result.rms=std::sqrt(result.rms/count);return result;
}
}

sms::Image correctBackground(sms::Image image,const Params& params,QJsonObject* record){
    const auto samples=readSamples(params.value("samples"),image);
    const auto strength=number(params,"strength",1,0,1);
    const auto mode=params.value("background-mode","保留中心背景");
    if(mode!="保留中心背景"&&mode!="中和背景颜色"&&mode!="减至零")throw std::runtime_error("未知的背景校正方式");
    std::array<Plane,3> planes;
    for(int c=0;c<image.c;++c)planes[c]=fit(samples,c);
    const double neutral=image.c==1?planes[0].center:.2126*planes[0].center+.7152*planes[1].center+.0722*planes[2].center;
    std::array<double,3> baseline{};
    QJsonArray channels,positions;
    for(int c=0;c<image.c;++c){
        const auto& p=planes[c];baseline[c]=mode=="减至零"?0:mode=="中和背景颜色"?neutral:p.center;
        channels.append(QJsonObject{{"center",p.center},{"slope_x_per_pixel",p.x},{"slope_y_per_pixel",p.y},{"sample_rms",p.rms},{"target",baseline[c]}});
    }
    if(record){
        for(const auto& s:samples){
            QJsonArray levels;for(int c=0;c<image.c;++c)levels.append(s.level[c]);
            positions.append(QJsonObject{{"x",s.x},{"y",s.y},{"size",s.size},{"medians",levels}});
        }
        *record={{"width",image.w},{"height",image.h},{"sample_coordinates","zero-based display pixels; right/down positive"},
            {"mode",mode},{"strength",strength},{"channels",channels},{"samples",positions}};
    }
    if(strength==0)return image;
    for(int y=0;y<image.h;++y){
        const auto dy=y-(image.h-1)*.5;
        for(int x=0;x<image.w;++x){
            const auto dx=x-(image.w-1)*.5;
            for(int c=0;c<image.c;++c){
                const auto& p=planes[c];
                image.at(x,y,c)-=float(strength*(p.center-baseline[c]+p.x*dx+p.y*dy));
            }
        }
    }
    return image;
}
