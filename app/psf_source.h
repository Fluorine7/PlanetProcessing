#pragma once
#include "panel_filters.h"
#include "richardson_lucy.h"

inline QString psfSource(const Params& p){
    return p.value("psf-source",p.value("psf-file").isEmpty()?"gaussian":"file");
}
inline sms::Image selectedPsf(const Params& p){
    const auto mode=psfSource(p);
    if(mode=="diffraction")return diffractionPsf(p);
    if(mode=="file"){
        if(p.value("psf-file").isEmpty())throw std::runtime_error("请选择单色 PSF 文件");
        return sms::readImage(p.value("psf-file").toStdWString());
    }
    if(mode=="missing-upstream")throw std::runtime_error("上游反卷积已旁路或移除，请启用上游或为本步单独选择 PSF");
    if(mode!="gaussian")throw std::runtime_error("未知的 PSF 来源");
    const auto sigma=number(p,"psf",2.5,.1,10);
    const int r=int(std::floor(4*sigma+.5));
    sms::Image kernel(2*r+1,2*r+1);
    for(int y=-r;y<=r;++y)for(int x=-r;x<=r;++x)
        kernel.at(x+r,y+r)=float(std::exp(-.5*(x*x+y*y)/(sigma*sigma)));
    return kernel;
}
inline pp::PsfOperator rlPsf(const Params& params){
    return psfSource(params)=="gaussian"?pp::PsfOperator{}:pp::customPsf(selectedPsf(params));
}
