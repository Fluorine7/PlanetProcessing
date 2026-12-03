#include "core.h"
#include <QTemporaryDir>
#include <fstream>
#include <cstring>
#include <iostream>

static void fixture(const std::filesystem::path& path,int w,int h,int color,int depth,bool big){
    std::array<unsigned char,178> header{};
    std::memcpy(header.data(),"LUCAM-RECORDER",14);
    auto put=[&](int offset,int v){for(int i=0;i<4;++i)header[offset+i]=static_cast<unsigned char>(v>>(i*8));};
    put(18,color);put(22,big);put(26,w);put(30,h);put(34,depth);put(38,2);
    std::ofstream out(path,std::ios::binary);out.write(reinterpret_cast<const char*>(header.data()),header.size());
    const int samples=2*w*h*((color==100||color==101)?3:1);
    for(int i=0;i<samples;++i){
        const unsigned val=(uint32_t(i)*32621u+(i%17)*757u+31u)&((1u<<depth)-1);
        if(depth<=8)out.put(char(val));
        else{out.put(char(big?val>>8:val));out.put(char(big?val:val>>8));}
    }
    out.close();if(!out)throw std::runtime_error("Cannot create SER fixture");
}
int main(){
    try{
        QTemporaryDir directory;if(!directory.isValid())throw std::runtime_error("temporary directory");
        const auto path=directory.filePath("fixture.ser").toStdWString();int cases=0;
        for(auto [w,h]:{std::pair{39,34},std::pair{1,7},std::pair{7,1}}){
            for(int color:{0,8,9,10,11,16,17,18,19,100,101})for(int depth:{8,12,16})for(bool big:{false,true}){
                fixture(path,w,h,color,depth,big);
                sms::SerReader source(path);const auto full=source.frame(1);
                const int sw=std::max(1,w/2),sh=std::max(1,h/3);const auto small=source.sampledFrame(1,sw,sh);
                for(int y=0;y<sh;++y)for(int x=0;x<sw;++x)for(int c=0;c<full.c;++c)
                    if(small.at(x,y,c)!=full.at(x*w/sw,y*h/sh,c))throw std::runtime_error("Sample differs from native pixel");
                if(w>7)for(const sms::Rect r:std::vector<sms::Rect>{{0,0,1,1},{w-2,h-1,2,1},{3,5,8,13},{4,4,16,12}}){
                    if(source.frame(1,-1,false,false,r).p!=sms::crop(full,r).p)throw std::runtime_error("ROI lost CFA parity or halo");
                    auto raw=source.frame(1,-1,true,true,r);
                    if(raw.p!=sms::crop(source.frame(1,-1,true,true),r).p)throw std::runtime_error("Raw ROI or endian override changed");
                }
                ++cases;
            }
        }
        std::cout<<cases<<" SER encodings and geometries passed\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
