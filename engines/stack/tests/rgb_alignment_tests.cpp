#include "core.h"
#include <iostream>

using namespace sms;

namespace {
constexpr std::array<float,3> dx{1.55f,0,-.45f},dy{-1.35f,0,.65f};
constexpr std::array<float,3> gain{1.23f,1,.8f},bias{.018f,0,.012f};

float scene(float x,float y){
    const float texture=.08f*std::sin(x*.22f+y*.11f)+.07f*std::cos(x*.10f-y*.31f)
                        +.05f*std::sin(x*.31f-y*.07f)+.035f*std::cos(x*.09f+y*.42f);
    const float disk=std::exp(-(x*x+y*y)/12000.f);
    return .04f+(.35f+texture)*disk;
}

Image makeRgb(std::array<float,3> scale){
    Image rgb(256,224,3);
    const float cx=(rgb.w-1)*.5f,cy=(rgb.h-1)*.5f;
    for(int y=0;y<rgb.h;++y)for(int x=0;x<rgb.w;++x)for(int c=0;c<3;++c)
        rgb.at(x,y,c)=bias[c]+gain[c]*scene((x-cx-dx[c])/scale[c],(y-cy-dy[c])/scale[c]);
    return rgb;
}

double channelRms(const Image& rgb,int channel){
    double squaredError=0;
    int count=0;
    for(int y=16;y<rgb.h-16;++y)for(int x=16;x<rgb.w-16;++x){
        const auto delta=(rgb.at(x,y,channel)-bias[channel])/gain[channel]-rgb.at(x,y,1);
        squaredError+=double(delta)*delta;
        ++count;
    }
    return std::sqrt(squaredError/count);
}

void expect(bool value,const char* message){
    if(!value)throw std::runtime_error(message);
}
}

int main(){try{
    const auto input=makeRgb({1.006f,1,.995f});
    auto translated=input,corrected=input;
    alignRGB(translated,Resampling::Cubic);
    alignRGB(corrected,Resampling::Cubic,true,true);
    for(size_t i=1;i<input.p.size();i+=3)expect(corrected.p[i]==input.p[i],"Green reference pixels changed");
    for(int c:{0,2}){
        const auto before=channelRms(translated,c),after=channelRms(corrected,c);
        std::cout<<(c==0?"R":"B")<<" alignment RMS: "<<before<<" -> "<<after<<'\n';
        expect(after<.001&&after<.2*before,"Channel registration left a magnification residual");
    }

    translated=makeRgb({1,1,1});
    corrected=translated;
    alignRGB(translated,Resampling::Cubic);
    alignRGB(corrected,Resampling::Cubic,true,true);
    expect(corrected.p==translated.p,"Translation alone must not trigger a scale change");

    Image ref(256,224),anisotropic(ref.w,ref.h),flat(ref.w,ref.h,1,.2f);
    const float cx=(ref.w-1)*.5f,cy=(ref.h-1)*.5f;
    for(int y=0;y<ref.h;++y)for(int x=0;x<ref.w;++x){
        ref.at(x,y)=scene(x-cx,y-cy);
        anisotropic.at(x,y)=scene((x-cx)/1.009f,(y-cy)/1.001f);
    }
    expect(refineChannelAlignment(ref,anisotropic,{}).scale==1.f,"Independent axis scales must not fit as an isotropic change");
    Image disk(264,272);
    for(int y=0;y<disk.h;++y)for(int x=0;x<disk.w;++x){
        const double u=x-(disk.w-1)*.5,v=y-(disk.h-1)*.5;
        const double r2=(u/100)*(u/100)+(v/94)*(v/94);
        disk.at(x,y)=float(.026+.57*std::exp(-1.85*r2)+
            .035*(std::cos(.15*u+.25*v)+.7*std::sin(.21*u-.09*v))*std::exp(-.75*r2));
    }
    const auto defocused=blur(disk,3.5f);
    const auto apparentShift=GlobalRegistration(disk,512,{},true).match(defocused);
    const auto blurOnly=refineChannelAlignment(disk,defocused,apparentShift);
    std::cout<<"Blur-only scale estimate: "<<blurOnly.scale<<'\n';
    expect(blurOnly.scale==1.f,"Different Gaussian blur must not trigger a magnification change");
    const auto reverseShift=GlobalRegistration(defocused,512,{},true).match(disk);
    expect(refineChannelAlignment(defocused,disk,reverseShift).scale==1.f,
           "A softer reference channel must not trigger a magnification change");
    constexpr float zoom=1.006f;
    const auto larger=blur(warpChannel(disk,{{},1/zoom},Resampling::Cubic),2.4f);
    const auto largerShift=GlobalRegistration(disk,512,{},true).match(larger);
    const auto withBlur=refineChannelAlignment(disk,larger,largerShift);
    expect(std::abs(withBlur.scale-zoom)<.001f,"Different Gaussian blur hid a real magnification change");
    const Shift known{.6f,-.7f};
    const auto noTexture=refineChannelAlignment(flat,flat,known);
    expect(noTexture.scale==1.f&&noTexture.shift.x==known.x&&noTexture.shift.y==known.y,
           "Without texture the original translation must remain available");
}catch(const std::exception& e){
    std::cerr<<e.what()<<'\n';
    return 1;
}}
