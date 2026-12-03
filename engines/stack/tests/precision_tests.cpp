#include "core.h"
#include <iostream>
#include <random>
#include <chrono>
#include <fstream>
#include <iomanip>
using namespace sms;
static int checks=0;
static void expect(bool ok,const char* label){++checks;if(!ok)throw std::runtime_error(label);}
static float scene(float x,float y,float angle){float cs=std::cos(angle),sn=std::sin(angle),u=cs*x+sn*y,v=-sn*x+cs*y;return .35f+.10f*std::sin(float(2*pi)*u*.073f)+.025f*std::cos(float(2*pi)*v*.047f)+.07f*std::exp(-((x-64)*(x-64)+(y-68)*(y-68))/600.f);}
int main(){try{
    auto directory=fs::path("test-output")/("precision-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(directory);std::ofstream records(directory/"cases.jsonl");if(!records)throw std::runtime_error("Cannot create precision test log");records<<std::setprecision(9);
    double axisError=0,coupledError=0;float worst=0;int n=0;std::mt19937 generator(124);std::normal_distribution<float> noise(0,1);
    for(int size:{24,49,64})for(int degrees:{0,30,45,60})for(float sigma:{0.f,.005f})for(int k=0;k<4;++k){float angle=float(degrees*pi/180),dx=k&1?.35f:-.35f,dy=k&2?.4f:-.4f;Image reference(129,137),moving(129,137);
        for(int y=0;y<reference.h;++y)for(int x=0;x<reference.w;++x){reference.at(x,y)=scene(float(x),float(y),angle);moving.at(x,y)=1.15f*scene(x-dx,y-dy,angle)+.03f+sigma*noise(generator);}
        auto axis=LocalRegistration(reference,63,67,size,8,false).match(moving),coupled=LocalRegistration(reference,63,67,size,8,true).match(moving);
        double a=std::hypot(axis.x-dx,axis.y-dy),b=std::hypot(coupled.x-dx,coupled.y-dy);axisError+=a*a;coupledError+=b*b;worst=std::max(worst,float(b));++n;
        records<<"{\"size\":"<<size<<",\"degrees\":"<<degrees<<",\"sigma\":"<<sigma<<",\"dx\":"<<dx<<",\"dy\":"<<dy<<",\"axis_x\":"<<axis.x<<",\"axis_y\":"<<axis.y<<",\"coupled_x\":"<<coupled.x<<",\"coupled_y\":"<<coupled.y<<",\"axis_error\":"<<a<<",\"coupled_error\":"<<b<<"}\n";
    }
    std::cout<<"analytic_cases="<<n<<" axis_rms_px="<<std::sqrt(axisError/n)<<" coupled_rms_px="<<std::sqrt(coupledError/n)<<" worst_coupled_px="<<worst<<"\n";
    expect(coupledError<axisError*.6,"Coupled 2D fitting improves diagonal analytic-texture shifts");expect(std::sqrt(coupledError/n)<.15,"Coupled subpixel fit remains accurate under independent Gaussian noise and brightness changes");expect(worst<.4,"Coupled peak fitting has bounded analytic-scene outliers");
    {Image image(97,101);for(int y=0;y<image.h;++y)for(int x=0;x<image.w;++x)image.at(x,y)=scene(float(x),float(y),.6f);
     for(int size:{25,49,64})for(auto centre:std::vector<AP>{{15,16,size},{48,50,size},{81,84,size}}){auto fit=LocalRegistration(image,centre.x,centre.y,size,8).match(image);expect(std::hypot(fit.x,fit.y)<1e-5&&fit.confidence>.999,"Integral checkerboard statistics preserve identity for clipped and odd patches");}
     auto shifted=warpRigid(image,{-2.f,3.f},0);auto exact=LocalRegistration(image,48,50,49,8).match(shifted);expect(std::hypot(exact.x-2,exact.y+3)<1e-4,"Checkerboard integrals preserve integer shift and sample parity");
     auto fractional=LocalRegistration(image,48,50,49,8).match(shifted,{2.f,-3.f});expect(std::hypot(fractional.x,fractional.y)<1e-4,"Integral statistics work with an initial fractional-window path");}
    {Image ramp(96,96);for(int y=0;y<96;++y)for(int x=0;x<96;++x)ramp.at(x,y)=.2f+.001f*x;auto fit=LocalRegistration(ramp,48,48,49,8).match(ramp);expect(std::hypot(fit.x,fit.y)<1e-5,"Degenerate gradient keeps the zero-displacement tie break");}
    {Image flat(64,64,1,.4f);auto fit=LocalRegistration(flat,32,32,24,8).match(flat);expect(fit.confidence==0&&fit.x==0&&fit.y==0,"Integral statistics retain featureless-patch rejection");}
    std::cout<<"precision_output="<<utf8(fs::absolute(directory/"cases.jsonl").wstring())<<"\n"<<checks<<" precision assertions passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<"\n";return 1;}}
