#include "image_statistics.h"
#include <QJsonArray>
#include <QJsonObject>
#include <array>
#include <cmath>
#include <limits>

sms::Image differenceImage(sms::Image input,const sms::Image& reference,const QString& mode,double gain,QJsonObject* record){
    if(input.w!=reference.w||input.h!=reference.h||input.c!=reference.c)
        throw std::runtime_error("两幅图像的尺寸和通道数必须相同，请先配准或提取相同通道");
    const bool absolute=mode=="绝对差";
    const double offset=mode=="中灰表示零差"?0.5:0.;
    if(!absolute&&offset==0&&mode!="带符号残差")throw std::runtime_error("未知的差异显示方式");
    struct Errors { double sum=0,magnitude=0,square=0,maximum=0; };
    std::array<Errors,3> errors{};
    const size_t count=size_t(input.w)*input.h;
    for(size_t i=0;i<count;++i)for(int c=0;c<input.c;++c){
        const auto index=i*input.c+c;const double delta=double(input.p[index])-reference.p[index];
        if(record){
            auto& error=errors[c];error.sum+=delta;error.magnitude+=std::abs(delta);
            error.square+=delta*delta;error.maximum=std::max(error.maximum,std::abs(delta));
        }
        input.p[index]=float(offset+gain*(absolute?std::abs(delta):delta));
    }
    if(record){
        QJsonArray channels;
        for(int c=0;c<input.c;++c){
            const auto& e=errors[c];channels.append(QJsonObject{{"mean_signed",e.sum/count},{"mean_absolute",e.magnitude/count},
                {"rms",std::sqrt(e.square/count)},{"max_absolute",e.maximum}});
        }
        *record={{"channels",channels},{"samples_per_channel",qint64(count)},{"measurement","input minus reference, unscaled linear samples"},{"mode",mode},{"gain",gain}};
    }
    return input;
}

namespace {
struct Channel {
    std::array<uint64_t,256> bins{};
    double low=std::numeric_limits<double>::infinity(),high=-low,mean=0,m2=0;
    uint64_t black=0,white=0;
    void add(double v,double inverseCount){
        low=std::min(low,v);high=std::max(high,v);
        const auto delta=v-mean;mean+=delta*inverseCount;m2+=delta*(v-mean);
        black+=v<=0;white+=v>=1;
        ++bins[size_t(std::min(255.,std::clamp(v,0.,1.)*256.))];
    }
    QJsonObject json(const char* id,uint64_t count) const{
        QJsonArray histogram;
        for(auto n:bins)histogram.append(qint64(n));
        return {{"id",id},{"min",low},{"max",high},{"mean",mean},{"sigma",std::sqrt(std::max(0.,m2/double(count)))},
                {"black",qint64(black)},{"white",qint64(white)},{"bins",histogram}};
    }
};
}
QJsonObject imageStatistics(const sms::Image& image,sms::Rect region){
    if(region.w==0&&region.h==0)region={0,0,image.w,image.h};
    if(region.w<=0||region.h<=0||region.x<0||region.y<0||
       int64_t(region.x)+region.w>image.w||int64_t(region.y)+region.h>image.h)
        throw std::runtime_error("统计区域超出图像范围");
    std::array<Channel,4> channels;
    uint64_t count=0;
    for(int y=region.y;y<region.y+region.h;++y){
        const float* p=image.p.data()+(size_t(y)*image.w+region.x)*image.c;
        for(int x=0;x<region.w;++x,p+=image.c){
            const double inverseCount=1./++count;
            if(image.c==3){
                channels[0].add(.2126*p[0]+.7152*p[1]+.0722*p[2],inverseCount);
                for(int c=0;c<3;++c)channels[c+1].add(p[c],inverseCount);
            }else channels[0].add(p[0],inverseCount);
        }
    }
    QJsonArray bands;
    static constexpr const char* names[]={"L","R","G","B"};
    for(int i=0;i<(image.c==3?4:1);++i)bands.append(channels[i].json(names[i],count));
    return {{"x",region.x},{"y",region.y},{"width",region.w},{"height",region.h},
            {"samples",qint64(count)},{"channels",bands}};
}
