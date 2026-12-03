#include "core.h"
namespace sms {
double observerFieldAngle(const ObserverRotation& observer,double secondsFromStart){
    const double latitude=observer.latitude*pi/180;
    const double altitude=observer.altitude*pi/180;
    const double azimuth=observer.azimuth*pi/180;
    const double declination=std::asin(std::clamp(std::sin(latitude)*std::sin(altitude)+
        std::cos(latitude)*std::cos(altitude)*std::cos(azimuth),-1.,1.));
    const double hourAngle=std::atan2(-std::sin(azimuth)*std::cos(altitude),
        std::cos(latitude)*std::sin(altitude)-std::sin(latitude)*std::cos(altitude)*std::cos(azimuth))+
        secondsFromStart*(2*pi/86164.0905);
    double x=std::sin(latitude)*std::cos(declination)-std::cos(latitude)*std::sin(declination)*std::cos(hourAngle);
    double y=std::cos(latitude)*std::sin(hourAngle);
    if(std::hypot(x,y)<1e-8)throw std::runtime_error("Field rotation is undefined at the zenith");
    return std::atan2(y,x)*180/pi;
}
static double correlation(const Image& ref,const Image& mov,Shift shift,float angle){
    double a=0,b=0,aa=0,bb=0,ab=0;int n=0;float cx=(ref.w-1)*.5f,cy=(ref.h-1)*.5f,cs=float(std::cos(angle*pi/180)),sn=float(std::sin(angle*pi/180));
    for(int y=6;y<ref.h-6;y+=2)for(int x=6;x<ref.w-6;x+=2){float sx=cx+cs*(x-cx)-sn*(y-cy)+shift.x,sy=cy+sn*(x-cx)+cs*(y-cy)+shift.y;if(sx<1||sy<1||sx>=mov.w-2||sy>=mov.h-2)continue;
        double v=ref.at(x,y),u=mov.sample(sx,sy);a+=v;b+=u;aa+=v*v;bb+=u*u;ab+=v*u;++n;}
    return n>32?(ab-a*b/n)/std::sqrt(std::max(1e-20,(aa-a*a/n)*(bb-b*b/n))):0;
}
struct RigidRegistration::Impl {
    GlobalRegistration global;Image reference;float scaleX=1,scaleY=1,maxAngle=0;
    struct Patch{float x,y;LocalRegistration matcher;};std::vector<Patch> patches;
    Impl(const Image& ref,bool automatic,float limit,Rect anchor,bool coupled):global(ref,512,anchor,coupled),maxAngle(automatic?limit:0){
        if(!automatic)return;float scale=std::min(1.f,256.f/std::max(ref.w,ref.h));
        reference=resize(gray(ref),std::max(8,int(ref.w*scale)),std::max(8,int(ref.h*scale)));scaleX=float(reference.w)/ref.w;scaleY=float(reference.h)/ref.h;
        int radius=std::clamp(int(std::ceil(std::max(reference.w,reference.h)*.5f*limit*pi/180))+3,8,40),size=std::min({64,reference.w-2*radius-4,reference.h-2*radius-4});
        if(size<16)return;
        for(int gy=1;gy<=3;++gy)for(int gx=1;gx<=3;++gx){int x=std::clamp(reference.w*gx/4,size/2+radius+1,reference.w-size/2-radius-1),y=std::clamp(reference.h*gy/4,size/2+radius+1,reference.h-size/2-radius-1);
            if(quality(crop(reference,{x-size/2,y-size/2,size,size}),2)>1e-9)patches.push_back({float(x),float(y),LocalRegistration(reference,x,y,size,radius,coupled)});}
    }
};
RigidRegistration::RigidRegistration(const Image& ref,bool automatic,float maxAngle,Rect anchor,bool coupled):data(std::make_shared<Impl>(ref,automatic,maxAngle,anchor,coupled)){}
RigidShift RigidRegistration::match(const Image& image,float knownAngle) const {
    const auto& d=*data;
    auto fixed=[&](float angle){Image rotated=warpRigid(image,{},angle);Shift s=d.global.match(rotated);float cs=float(std::cos(angle*pi/180)),sn=float(std::sin(angle*pi/180));return RigidShift{{cs*s.x-sn*s.y,sn*s.x+cs*s.y,s.confidence},angle};};
    if(knownAngle!=0)return fixed(knownAngle);
    Shift base=d.global.match(image);if(d.patches.size()<3)return {base,0};
    Image moving=resize(gray(image),d.reference.w,d.reference.h);Shift smallShift{base.x*d.scaleX,base.y*d.scaleY,base.confidence};Image shifted=translate(moving,smallShift);
    struct Match{float x,y,dx,dy;double weight;};std::vector<Match> matches;
    for(auto& p:d.patches){auto s=p.matcher.match(shifted);if(s.confidence>.7f)matches.push_back({p.x,p.y,s.x,s.y,std::pow(s.confidence,4)});}
    if(matches.size()<3)return {base,0};double theta=0,tx=0,ty=0,dispersion=0;
    for(int iteration=0;iteration<3;++iteration){double total=0,mx=0,my=0,mdx=0,mdy=0;
        for(auto m:matches){total+=m.weight;mx+=m.weight*m.x;my+=m.weight*m.y;mdx+=m.weight*m.dx;mdy+=m.weight*m.dy;}if(total<1e-8)return {base,0};mx/=total;my/=total;mdx/=total;mdy/=total;
        double cross=0;dispersion=0;for(auto m:matches){double x=m.x-mx,y=m.y-my;cross+=m.weight*(x*(m.dy-mdy)-y*(m.dx-mdx));dispersion+=m.weight*(x*x+y*y);}
        if(dispersion<d.reference.w*d.reference.h*.01)return {base,0};theta=cross/dispersion;tx=mdx+theta*my;ty=mdy-theta*mx;
        for(auto& m:matches){double error=std::hypot(m.dx-(tx-theta*m.y),m.dy-(ty+theta*m.x));if(error>1)m.weight/=error;}
    }
    float angle=float(theta*180/pi);if(!std::isfinite(angle)||std::abs(angle)>d.maxAngle||std::abs(angle)<.01f)return {base,0};
    auto candidate=fixed(angle);Shift candidateSmall{candidate.shift.x*d.scaleX,candidate.shift.y*d.scaleY,candidate.shift.confidence};
    if(correlation(d.reference,moving,candidateSmall,angle)<=correlation(d.reference,moving,smallShift,0)+1e-6)return {base,0};
    return candidate;
}
}
