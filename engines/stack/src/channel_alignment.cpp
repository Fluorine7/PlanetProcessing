#include "core.h"

namespace sms {
namespace {
struct PatchShift {
    double x,y,dx,dy;
};

struct ScaleFit {
    double dx,dy,slope,xx,yy,xd,yd;
};

double median(std::vector<double> values){
    auto middle=values.begin()+values.size()/2;
    std::nth_element(values.begin(),middle,values.end());
    return *middle;
}

std::optional<ScaleFit> fitScale(const std::vector<PatchShift>& patches){
    if(patches.size()<6)return {};
    const auto [left,right]=std::minmax_element(patches.begin(),patches.end(),
        [](const auto& a,const auto& b){return a.x<b.x;});
    const auto [top,bottom]=std::minmax_element(patches.begin(),patches.end(),
        [](const auto& a,const auto& b){return a.y<b.y;});
    if(right->x-left->x<32||bottom->y-top->y<32)return {};

    double mx=0,my=0,mdx=0,mdy=0;
    for(const auto& p:patches){mx+=p.x;my+=p.y;mdx+=p.dx;mdy+=p.dy;}
    const double n=double(patches.size());
    mx/=n;my/=n;mdx/=n;mdy/=n;
    double xx=0,yy=0,xd=0,yd=0;
    for(const auto& p:patches){
        const double x=p.x-mx,y=p.y-my;
        xx+=x*x;yy+=y*y;xd+=x*(p.dx-mdx);yd+=y*(p.dy-mdy);
    }

    // Local inverse sampling offsets follow d(p) = shift + (scale - 1) * p.
    const double slope=(xd+yd)/(xx+yy);
    return ScaleFit{mdx-slope*mx,mdy-slope*my,slope,xx,yy,xd,yd};
}

double residual(const PatchShift& p,const ScaleFit& fit){
    return std::hypot(p.dx-fit.dx-fit.slope*p.x,p.dy-fit.dy-fit.slope*p.y);
}

Image channelDetail(const Image& image){
    auto detail=blur(image,1.2f);
    const auto background=blur(detail,4.f);
    for(size_t i=0;i<detail.p.size();++i)detail.p[i]-=background.p[i];
    return detail;
}

double blurredMatch(const Image& reference,const Image& moving,Shift shift,int psfMargin){
    // Exclude the clipped convolution border and keep both transforms on the
    // same overlap. Correlation removes gain and background differences.
    const int margin=psfMargin+int(std::ceil(std::max(std::abs(shift.x),std::abs(shift.y))));
    double a=0,b=0,aa=0,bb=0,ab=0;
    int count=0;
    for(int y=margin;y<reference.h-margin;y+=2)
        for(int x=margin;x<reference.w-margin;x+=2){
            const double u=reference.at(x,y),v=moving.sample(x+shift.x,y+shift.y);
            a+=u;b+=v;aa+=u*u;bb+=v*v;ab+=u*v;++count;
        }
    if(count<16)return 0;
    const double norm=(aa-a*a/count)*(bb-b*b/count);
    return norm>1e-20?(ab-a*b/count)/std::sqrt(norm):0.;
}

double relativeBlur(const Image& reference,const Image& moving,Shift initial){
    constexpr double maxSigma=8;
    const double scale=std::min(1.,192./std::max(reference.w,reference.h));
    const int w=std::max(1,int(std::round(reference.w*scale))),h=std::max(1,int(std::round(reference.h*scale)));
    const auto a=resize(reference,w,h),b=resize(moving,w,h);
    const Shift shift{initial.x*w/reference.w,initial.y*h/reference.h,0};
    const int margin=int(std::ceil(3*maxSigma*scale))+2;
    const auto baseline=blurredMatch(a,b,shift,margin);
    const auto score=[&](double variance){
        const float sigma=float(std::sqrt(std::abs(variance))*scale);
        return variance>=0?blurredMatch(blur(a,sigma),b,shift,margin):blurredMatch(a,blur(b,sigma),shift,margin);
    };
    // Fit only a relative Gaussian PSF here. Compare local positions after
    // bringing both channels to the same resolution, leaving the pixels used
    // for the final geometric warp untouched.
    constexpr double fraction=.6180339887498949;
    double lo=-maxSigma*maxSigma,hi=maxSigma*maxSigma;
    double left=hi-(hi-lo)*fraction,right=lo+(hi-lo)*fraction;
    double leftScore=score(left),rightScore=score(right);
    for(int i=0;i<16;++i){
        if(leftScore<rightScore){
            lo=left;left=right;leftScore=rightScore;
            right=lo+(hi-lo)*fraction;rightScore=score(right);
        }else{
            hi=right;right=left;rightScore=leftScore;
            left=hi-(hi-lo)*fraction;leftScore=score(left);
        }
    }
    if(std::max(leftScore,rightScore)-baseline<std::max(1e-8,.01*(1-baseline)))return 0;
    const double variance=leftScore>rightScore?left:right;
    return std::copysign(std::sqrt(std::abs(variance)),variance);
}
}

ChannelAlignment refineChannelAlignment(const Image& reference,const Image& moving,Shift initial,bool coupled){
    const ChannelAlignment fallback{initial,1.f};
    if(reference.c!=1||moving.c!=1||reference.w!=moving.w||reference.h!=moving.h)
        throw std::runtime_error("Channel alignment needs equally sized grayscale planes");
    const int w=reference.w,h=reference.h;
    if(std::min(w,h)<64||!(std::abs(initial.x)<w*.25f&&std::abs(initial.y)<h*.25f))return fallback;
    constexpr double maxScaleError=.01;
    const int size=std::clamp(std::min(w,h)/5,24,64)&~1;
    const int radius=std::clamp(int(std::ceil(maxScaleError*std::max(w,h)))+2,4,48);
    const double blurDifference=relativeBlur(reference,moving,initial);
    const int margin=std::max(radius+2,int(std::ceil(3*std::abs(blurDifference)))+4);
    const int marginX=size/2+margin+int(std::ceil(std::abs(initial.x)));
    const int marginY=size/2+margin+int(std::ceil(std::abs(initial.y)));
    if(w-1-2*marginX<32||h-1-2*marginY<32)return fallback;

    constexpr int grid=5;
    const double cx=(w-1)*.5,cy=(h-1)*.5;
    std::vector<PatchShift> patches;
    patches.reserve(grid*grid);
    const auto referenceDetail=blurDifference>0?channelDetail(blur(reference,float(blurDifference))):channelDetail(reference);
    const auto movingDetail=blurDifference<0?channelDetail(blur(moving,float(-blurDifference))):channelDetail(moving);
    for(int row=0;row<grid;++row)for(int col=0;col<grid;++col){
        const int x=marginX+int(int64_t(w-1-2*marginX)*col/(grid-1));
        const int y=marginY+int(int64_t(h-1-2*marginY)*row/(grid-1));
        const auto shift=LocalRegistration(referenceDetail,x,y,size,radius,coupled).match(movingDetail,initial);
        if(shift.confidence>=.90f&&std::max(std::abs(shift.x),std::abs(shift.y))<radius)
            patches.push_back({x-.5-cx,y-.5-cy,double(initial.x)+shift.x,double(initial.y)+shift.y});
    }
    auto fit=fitScale(patches);
    if(!fit)return fallback;
    std::vector<double> errors;
    errors.reserve(patches.size());
    for(const auto& patch:patches)errors.push_back(residual(patch,*fit));
    const double center=median(errors);
    for(auto& error:errors)error=std::abs(error-center);
    const double limit=center+std::max(.05,4*median(std::move(errors)));
    std::erase_if(patches,[&](const auto& patch){return residual(patch,*fit)>limit;});
    fit=fitScale(patches);
    if(!fit)return fallback;

    double squaredError=0;
    for(const auto& patch:patches){
        const double error=residual(patch,*fit);
        squaredError+=error*error;
    }
    // Accept a measurable isotropic scale only when both axes support it.
    const double noise=std::max(.025,std::sqrt(squaredError/(2*patches.size()-3)));
    const double significance=3*noise/std::sqrt(fit->xx+fit->yy);
    const double axisDifference=std::abs(fit->xd/fit->xx-fit->yd/fit->yy);
    const double axisUncertainty=3*noise*std::sqrt(1/fit->xx+1/fit->yy);
    if(!(std::abs(fit->slope)>significance&&std::abs(fit->slope)<=maxScaleError&&axisDifference<=axisUncertainty))
        return fallback;
    return {{float(fit->dx),float(fit->dy),initial.confidence},float(1+fit->slope)};
}
}
