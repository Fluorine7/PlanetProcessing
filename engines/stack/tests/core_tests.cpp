#include "core.h"
#include <iostream>
#include <fstream>
#include <random>
#include <cstring>
#include <chrono>
#include <omp.h>
using namespace sms;
static int assertions=0;
static void expect(bool ok,const char* text){++assertions;if(!ok)throw std::runtime_error(text);}
static Image scene(int w=128,int h=128){Image a(w,h);for(int y=0;y<h;++y)for(int x=0;x<w;++x){float r=std::hypot(x-w*.47f,y-h*.52f);a.at(x,y)=.1f+.6f*std::exp(-r*r/450.f)+.12f*std::sin(x*.32f)*std::cos(y*.23f)*std::exp(-r*r/1200.f);}return a;}
static double mse(const Image& a,const Image& b,int margin=12){double s=0;int n=0;for(int y=margin;y<a.h-margin;++y)for(int x=margin;x<a.w-margin;++x){double d=a.at(x,y)-b.at(x,y);s+=d*d;++n;}return s/n;}
static void put32(std::vector<uint8_t>& b,int off,uint32_t v){for(int i=0;i<4;++i)b[off+i]=uint8_t(v>>(i*8));}
static void serFile(const fs::path& path,const std::vector<Image>& frames,int bits=16,int color=0,int endian=0){std::vector<uint8_t> head(178);std::memcpy(head.data(),"LUCAM-RECORDER",14);put32(head,18,color);put32(head,22,endian);put32(head,26,frames[0].w);put32(head,30,frames[0].h);put32(head,34,bits);put32(head,38,uint32_t(frames.size()));std::ofstream f(path,std::ios::binary);f.write(reinterpret_cast<char*>(head.data()),head.size());for(auto& a:frames)for(float v:a.p){uint16_t n=uint16_t(std::round(v*(bits<=8?255:65535)));if(bits<=8)f.put(char(n));else if(endian){f.put(char(n>>8));f.put(char(n));}else{f.put(char(n));f.put(char(n>>8));}}}
int main(){try{
    fs::path dir=fs::path("test-output")/std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());fs::create_directories(dir);
    auto a=scene();std::vector<Complex> f=spectrum(a,128,128);fft2(f,128,128,true);float err=0;for(size_t i=0;i<a.p.size();++i)err=std::max(err,std::abs(a.p[i]-f[i].real()));expect(err<1e-5f,"FFT round trip precision");
    auto moved=translate(a,{-3.25f,2.4f});auto s=phaseCorrelate(a,moved);std::cout<<"phase shift "<<s.x<<","<<s.y<<"\n";expect(std::abs(s.x-3.25)<.6&&std::abs(s.y+2.4)<.6,"Phase correlation sign and subpixel accuracy");
    auto local=localRegister(a,moved,64,64,64,8);expect(std::abs(local.x-3.25)<.25&&std::abs(local.y+2.4)<.25,"Local ZNCC subpixel accuracy");
    {Image flat(64,64,1,.5f);auto shift=localRegister(flat,flat,32,32,32,8);expect(shift.confidence==0&&shift.x==0&&shift.y==0,"Featureless AP is rejected without arbitrary displacement");}
    {Image ramp(128,128);for(int y=0;y<128;++y)for(int x=0;x<128;++x)ramp.at(x,y)=.2f+.003f*x;auto shift=localRegister(ramp,ramp,64,64,64,8);expect(std::hypot(shift.x,shift.y)<.1f,"Ambiguous linear gradient prefers zero displacement");}
    {LocalRegistration patch(a,64,64,64,8);auto residual=patch.match(moved,{3.25f,-2.4f});expect(std::hypot(residual.x,residual.y)<.15f,"Fractional initial displacement is refined locally");
     GlobalRegistration matcher(a);std::vector<Shift> shifts(8);
     #pragma omp parallel for
     for(int i=0;i<8;++i)shifts[i]=matcher.match(moved);
     expect(std::all_of(shifts.begin(),shifts.end(),[&](auto q){return std::abs(q.x-s.x)<1e-5&&std::abs(q.y-s.y)<1e-5;}),"Cached reference matching is thread safe and deterministic");}
    expect(mse(a,translate(moved,s))<mse(a,moved)*.1,"Registration reduces distortion");expect(quality(a,4)>quality(blur(a,2),4),"Quality ranks sharp above blurred");
    for(int endian:{0,1}){auto path=dir/("endian"+std::to_string(endian)+".ser");serFile(path,{a},16,0,endian);SerReader reader(path);expect(mse(a,reader.frame(0))<1e-9,"SER 16-bit endian values");expect(reader.info.frameBytes==128*128*2,"SER frame byte count");}
    {Image bayer(8,8);for(int y=0;y<8;++y)for(int x=0;x<8;++x)bayer.at(x,y)=(y%2==0&&x%2==0)?.8f:(y%2&&x%2)?.2f:.5f;serFile(dir/"bayer.ser",{bayer},8,8);SerReader r(dir/"bayer.ser");Image rgb=r.frame(0);expect(rgb.c==3&&std::abs(rgb.at(4,4,0)-.8)<.01&&std::abs(rgb.at(4,4,1)-.5)<.01&&std::abs(rgb.at(4,4,2)-.2)<.01,"Bayer channel order");}
    {std::ofstream fbad(dir/"truncated.ser",std::ios::binary);fbad<<"broken";fbad.close();bool thrown=false;try{SerReader b(dir/"truncated.ser");}catch(...){thrown=true;}expect(thrown,"Reject truncated files");}
    writeTiff(dir/"mono.tif",a);expect(mse(a,readImage(dir/"mono.tif"))<1e-9,"16-bit TIFF round trip");
    {Image rgb(32,32,3);for(int y=0;y<32;++y)for(int x=0;x<32;++x){rgb.at(x,y,0)=.8f;rgb.at(x,y,1)=.4f;rgb.at(x,y,2)=.1f;}writeTiff(dir/"rgb.tif",rgb);auto b=readImage(dir/"rgb.tif");expect(b.c==3&&std::abs(b.at(4,4,0)-.8f)<1e-4&&std::abs(b.at(4,4,2)-.1f)<1e-4,"48-bit RGB TIFF round trip");}
    std::mt19937 rng(42);std::normal_distribution<float> noise(0,.02f);std::vector<Image> burst;
    for(int i=0;i<16;++i){auto im=translate(a,{float(i%4)*.25f,float(i/4)*.25f});for(float& v:im.p)v=std::clamp(v+noise(rng),0.f,1.f);burst.push_back(im);}serFile(dir/"burst.ser",burst);
    SerReader reader(dir/"burst.ser");Options o;o.percentages={100};o.referenceFrames=8;o.local=false;o.threads=2;Pipeline pipeline(reader,o);auto analysis=pipeline.analyze();auto stack=pipeline.stack(analysis,16);auto alignedStack=translate(stack.image,phaseCorrelate(a,stack.image));std::cout<<"noise single="<<mse(burst[0],a)<<" stack="<<mse(alignedStack,a)<<"\n";expect(mse(alignedStack,a)<mse(burst[0],a)*.5,"Stack reduces noise on synthetic burst");
    o.local=true;o.apSize=32;o.multiScale=false;Pipeline map(reader,o);auto ma=map.analyze();expect(!ma.aps.empty(),"Auto APs detect textured image");auto mr=map.stack(ma,8);expect(std::isfinite(mean(mr.image))&&mr.used==8,"Local quality stacking yields finite image");
    o.local=false;o.drizzle=1.5f;Pipeline drizzle(reader,o);auto d=drizzle.stack(analysis,16);expect(d.image.w==192&&d.image.h==192,"Drizzle output size");expect(std::abs(mean(d.image)-mean(stack.image))<.01,"Drizzle preserves surface brightness");
    {Options off;off.local=false;off.threads=2;off.method=Options::Method::Speckle;off.speckleStrength=0;Pipeline inactive(reader,off);auto zero=inactive.stack(analysis,16);expect(zero.image.p==stack.image.p&&zero.speckleFrames==0&&zero.speckleStatus=="disabled_zero_strength","Zero speckle strength skips reconstruction and exactly preserves ordinary stack");
     off.speckleStrength=.45f;Pipeline one(reader,off);auto single=one.stack(analysis,1);expect(single.speckleFrames==0&&single.speckleStatus=="fewer_than_two_frames","Single-frame speckle request safely falls back to direct stack");}
    Options sp;sp.speckleMaxGain=1;auto rec=speckleReconstruct({a,a},sp);expect(mse(a,rec)<.00005,"Speckle unity gain preserves identical scene");
    {Options off;off.local=false;off.threads=2;off.method=Options::Method::Fourier;off.fourierStrength=0;Pipeline disabled(reader,off);auto result=disabled.stack(analysis,16);expect(result.image.p==stack.image.p&&result.fourierFrames==0&&result.fourierStatus=="disabled_zero_strength","Zero Fourier strength preserves the ordinary stack exactly");off.fourierStrength=.65f;Pipeline one(reader,off);auto single=one.stack(analysis,1);expect(single.fourierFrames==0&&single.fourierStatus=="fewer_than_two_frames","Single-frame Fourier request falls back safely");}
    sp.speckleMaxGain=2;rec=speckleReconstruct(burst,sp);expect(std::isfinite(mean(rec))&&mean(rec)>.05&&mean(rec)<.5,"Knox-Thompson output finite and photometrically bounded");
    {Image sample=scene(192,160);std::vector<Image> tiles{sample,blur(sample,.4f),sample};
     omp_set_num_threads(1);Image serial=speckleReconstruct(tiles,sp);omp_set_num_threads(4);Image parallel=speckleReconstruct(tiles,sp);
     float difference=0;for(size_t i=0;i<serial.p.size();++i)difference=std::max(difference,std::abs(serial.p[i]-parallel.p[i]));expect(difference<1e-7f,"Parallel overlapping speckle tiles match serial output");}
    {std::atomic<bool> stop=true;bool threw=false;try{speckleReconstruct(burst,sp,{},&stop);}catch(const std::exception& e){threw=std::string(e.what())=="Cancelled";}expect(threw,"Speckle cancellation at tile boundary");
     threw=false;try{Pipeline cancelled(reader,o,{},&stop);cancelled.analyze();}catch(const std::exception& e){threw=std::string(e.what())=="Cancelled";}expect(threw,"Analysis cancellation propagates from OpenMP workers");}
    {Options bad;bad.drizzle=std::nanf("");bool threw=false;try{Pipeline p(reader,bad);}catch(...){threw=true;}expect(threw,"Reject non-finite processing options");}
    {bool threw=false;try{writeTiff(dir/"mono.tif",Image(128,128,1,0));}catch(...){threw=true;}expect(threw&&mse(a,readImage(dir/"mono.tif"))<1e-9,"Existing output remains unchanged");}
    {Image smooth=blur(a,2.5f);std::vector<Image> varying;
     for(int i=0;i<16;++i){Image f=a;for(int y=0;y<a.h;++y)for(int x=0;x<a.w;++x){float blend=std::clamp((x-60.f)/8,0.f,1.f);if(i%2)blend=1-blend;f.at(x,y)=(1-blend)*a.at(x,y)+blend*smooth.at(x,y);}varying.push_back(f);}
     serFile(dir/"local-varying.ser",varying);SerReader vr(dir/"local-varying.ser");Options localOpt;localOpt.apSize=32;localOpt.multiScale=false;localOpt.threads=2;localOpt.apMinContrast=.0001f;Pipeline lp(vr,localOpt);auto la=lp.analyze();auto lr=lp.stack(la,8);
     localOpt.local=false;Pipeline gp(vr,localOpt);auto ga=gp.analyze();auto gr=gp.stack(ga,8);double localError=mse(a,translate(lr.image,phaseCorrelate(a,lr.image))),globalError=mse(a,translate(gr.image,phaseCorrelate(a,gr.image)));
     std::cout<<"spatially varying blur mse local="<<localError<<" global="<<globalError<<"\n";expect(localError<globalError*.9,"Local AP selection improves spatially varying seeing");}
    {Image truth=scene(192,192);std::vector<Image> warps;
     for(int i=0;i<8;++i){Image warped(192,192);float sign=i%2?1.f:-1.f;
       for(int y=0;y<192;++y)for(int x=0;x<192;++x)warped.at(x,y)=truth.sample(x+sign*2.f*std::sin(float(2*pi*y/192)),y+sign*1.5f*std::sin(float(2*pi*x/192)));
       warps.push_back(std::move(warped));}
     serFile(dir/"warps.ser",warps);SerReader wr(dir/"warps.ser");Options warpOpt;warpOpt.apSize=32;warpOpt.multiScale=false;warpOpt.threads=2;warpOpt.apMinContrast=.0001f;
     Analysis known;known.reference=truth;known.aps=makeAPs(truth,warpOpt);for(int i=0;i<8;++i)known.frames.push_back({uint32_t(i),1,{0,0,1},true});
     Pipeline registered(wr,warpOpt);auto good=registered.stack(known,8);known.aps.clear();auto global=registered.stack(known,8);
     double localError=mse(truth,good.image),globalError=mse(truth,global.image);std::cout<<"smooth deformation mse local="<<localError<<" global="<<globalError<<"\n";
     expect(localError<globalError*.8,"Local displacement field corrects known nonrigid seeing");
     known.aps=makeAPs(truth,warpOpt);warpOpt.method=Options::Method::Fourier;Pipeline localFourier(wr,warpOpt);auto flocal=localFourier.stack(known,8);known.aps.clear();auto fglobal=localFourier.stack(known,8);
     expect(flocal.fourierFrames==8&&flocal.speckleFrames==0&&mse(truth,flocal.image)<mse(truth,fglobal.image)*.8,"Fourier cache applies local destretch on a known deformation field");
     warpOpt.fourierPower=0;Pipeline noPower(wr,warpOpt);auto disabled=noPower.stack(known,8);expect(disabled.image.p==global.image.p&&disabled.fourierStatus=="disabled_zero_power","Zero Fourier power skips spectral work and preserves the base exactly");}
    std::cout<<assertions<<" assertions passed\n";return 0;
}catch(const std::exception& e){std::cerr<<"FAILED: "<<e.what()<<"\n";return 1;}}
