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
    const int marginX=size/2+radius+int(std::ceil(std::abs(initial.x)))+2;
    const int marginY=size/2+radius+int(std::ceil(std::abs(initial.y)))+2;
    if(w-1-2*marginX<32||h-1-2*marginY<32)return fallback;

    constexpr int grid=5;
    const double cx=(w-1)*.5,cy=(h-1)*.5;
    std::vector<PatchShift> patches;
    patches.reserve(grid*grid);
    for(int row=0;row<grid;++row)for(int col=0;col<grid;++col){
        const int x=marginX+int(int64_t(w-1-2*marginX)*col/(grid-1));
        const int y=marginY+int(int64_t(h-1-2*marginY)*row/(grid-1));
        const auto shift=LocalRegistration(reference,x,y,size,radius,coupled).match(moving,initial);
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
