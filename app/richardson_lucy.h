#pragma once
#include "solar.hpp"
#include <functional>

// C++ port of rl(), mask_for() and the luminance blend in SunMoonPlanetStack's
// scripts/saturn_20261106_sharpen.py. The Gaussian uses SciPy's reflect boundary
// and default four-sigma truncation. All radii are in original image pixels.
namespace pp {
inline int reflected(int x,int length) {
    int value=x%(2*length);
    if(value<0)value+=2*length;
    return value<length?value:2*length-1-value;
}
inline solar::Image gaussian(const solar::Image& image,double sigma) {
    const int radius=int(std::floor(4*sigma+.5));
    std::vector<double> taps(2*radius+1);
    double sum=0;
    for(int k=-radius;k<=radius;++k){taps[k+radius]=std::exp(-.5*k*k/(sigma*sigma));sum+=taps[k+radius];}
    for(auto& tap:taps)tap/=sum;
    solar::Image temp(image.w,image.h),result(image.w,image.h);
    for(int y=0;y<image.h;++y)for(int x=0;x<image.w;++x){
        double v=0;for(int k=-radius;k<=radius;++k)v+=taps[k+radius]*image.at(reflected(x+k,image.w),y);
        temp.at(x,y)=float(v);
    }
    for(int y=0;y<image.h;++y)for(int x=0;x<image.w;++x){
        double v=0;for(int k=-radius;k<=radius;++k)v+=taps[k+radius]*temp.at(x,reflected(y+k,image.h));
        result.at(x,y)=float(v);
    }
    return result;
}
inline solar::Image richardsonLucy(const solar::Image& input,double sigma,int iterations,double blend,
                                  const std::function<void(int,int)>& progress={}) {
    solar::Image observed=input;
    for(auto& v:observed.p)v=std::max(v,1e-8f);
    auto estimate=observed;
    if(progress)progress(0,iterations);
    for(int step=0;step<iterations;++step){
        auto ratio=gaussian(estimate,sigma);
        for(size_t i=0;i<ratio.p.size();++i)ratio.p[i]=observed.p[i]/std::max(ratio.p[i],1e-8f);
        auto correction=gaussian(ratio,sigma);
        for(size_t i=0;i<estimate.p.size();++i)estimate.p[i]*=correction.p[i];
        if(progress)progress(step+1,iterations);
    }
    auto mask=gaussian(input,2);
    for(auto& v:mask.p){float t=std::clamp((v-.006f)/.024f,0.f,1.f);v=t*t*(3-2*t);}
    mask=gaussian(mask,1);
    for(size_t i=0;i<estimate.p.size();++i)estimate.p[i]=input.p[i]+float(blend)*mask.p[i]*(estimate.p[i]-input.p[i]);
    return estimate;
}
}
