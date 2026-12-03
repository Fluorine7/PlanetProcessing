#include "core.h"
#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
using namespace sms;
static int checks=0;
static void expect(bool ok,const char* label){++checks;if(!ok)throw std::runtime_error(label);}
static float scene(float x,float y){return .4f+.12f*std::sin(x*.23f)*std::cos(y*.17f)+.07f*std::sin(x*.07f+y*.16f);}
static void makeSer(const fs::path& path){
    std::vector<uint8_t> header(178);std::memcpy(header.data(),"LUCAM-RECORDER",14);
    auto put=[&](int offset,uint32_t value){for(int i=0;i<4;++i)header[offset+i]=uint8_t(value>>(8*i));};
    put(26,96);put(30,88);put(34,16);put(38,12);std::ofstream file(path,std::ios::binary);file.write(reinterpret_cast<char*>(header.data()),header.size());
    for(int i=0;i<12;++i)for(int y=0;y<88;++y)for(int x=0;x<96;++x){uint16_t value=uint16_t(std::round(65535*scene(x-.4f*std::sin(float(i)),y-.3f*std::cos(float(i)))));file.put(char(value));file.put(char(value>>8));}
}
int main(){try{
    auto directory=fs::path("test-output")/("tracking-cache-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));fs::create_directories(directory);auto file=directory/"source.ser";makeSer(file);SerReader source(file);
    for(auto sampler:{Resampling::Linear,Resampling::Cubic}){
        Options opt;opt.resampling=sampler;opt.threads=2;opt.apSize=24;opt.referenceFrames=4;
        Pipeline pipeline(source,opt);Analysis a=pipeline.analyze();
        expect(a.trackingCache.size()==12&&a.trackingCacheBytes==12ull*96*88*sizeof(float),"Analysis retains matching images within the bounded cache");
        auto cached=pipeline.stack(a,8);Analysis plain=a;plain.trackingCache.clear();auto uncached=pipeline.stack(plain,8);
        expect(cached.trackingCacheHits>0&&cached.trackingCacheMisses==0,"Compatible selected frames reuse their actual matching images");
        expect(cached.image.p==uncached.image.p&&cached.coverage.p==uncached.coverage.p,"Cached and recomputed stacks preserve every image and coverage sample");
        Analysis stale=a;for(auto& frame:stale.trackingCache)++frame.index;auto rejected=pipeline.stack(stale,8);
        expect(rejected.trackingCacheHits==0&&rejected.image.p==uncached.image.p,"Frame identity mismatch falls back without changing output");
        stale=a;stale.trackingCacheStamp+=fs::file_time_type::duration(1);rejected=pipeline.stack(stale,8);
        expect(rejected.trackingCacheHits==0&&rejected.image.p==uncached.image.p,"Stale source timestamp disables reuse");
        Options changed=opt;changed.resampling=sampler==Resampling::Linear?Resampling::Cubic:Resampling::Linear;Pipeline other(source,changed);
        auto withStaleSampler=other.stack(a,8),withoutCache=other.stack(plain,8);
        expect(withStaleSampler.trackingCacheHits==0&&withStaleSampler.image.p==withoutCache.image.p,"Changing interpolation cannot reuse old matching images");
        Image dark(96,88,1,.02f);auto darkPath=directory/(sampler==Resampling::Linear?"dark-linear.tif":"dark-cubic.tif");writeTiff(darkPath,dark);changed=opt;changed.dark=darkPath;Pipeline calibrated(source,changed);
        auto withOldCalibration=calibrated.stack(a,8),calibratedPlain=calibrated.stack(plain,8);
        expect(withOldCalibration.trackingCacheHits==0&&withOldCalibration.image.p==calibratedPlain.image.p,"Actual calibration data participates in reuse eligibility");
    }
    Options two;two.threads=2;two.apSize=24;two.referenceFrames=4;two.doubleReference=true;Pipeline p(source,two);auto a=p.analyze();auto first=p.stack(a,8);a.trackingCache.clear();auto second=p.stack(a,8);
    expect(a.referencePasses==2&&first.trackingCacheHits>0&&first.image.p==second.image.p,"Rebuilt reference refreshes cached shifts before the final stack");
    std::cout<<checks<<" tracking-cache assertions passed\n";return 0;
}catch(const std::exception& error){std::cerr<<"FAILED: "<<error.what()<<"\n";return 1;}}
