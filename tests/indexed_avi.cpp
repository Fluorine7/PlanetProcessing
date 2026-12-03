#include "core.h"
#include "indexed_avi.h"
#include <QFile>
#include <QTemporaryDir>
#include <iostream>

namespace {
using Bytes=QByteArray;
void set32(Bytes& out,int offset,uint32_t value){
    for(int b=0;b<4;++b)out[offset+b]=char(value>>(8*b));
}
void set64(Bytes& out,int offset,uint64_t value){set32(out,offset,uint32_t(value));set32(out,offset+4,uint32_t(value>>32));}
Bytes chunk(const char* name,Bytes data){
    Bytes header(name,4);header.resize(8);set32(header,4,uint32_t(data.size()));
    if(data.size()%2)data.append('\0');
    return header+data;
}
Bytes list(const char* type,Bytes fields){return chunk("LIST",Bytes(type,4)+fields);}
Bytes riff(const char* type,Bytes fields){return chunk("RIFF",Bytes(type,4)+fields);}
Bytes fixture(){
    Bytes stream(56,0);stream.replace(0,4,"vids");stream.replace(4,4,"DIB ");
    set32(stream,20,1);set32(stream,24,30);set32(stream,32,2);
    Bytes format(40,0);set32(format,0,40);set32(format,4,2);set32(format,8,2);
    format[12]=1;format[14]=24;
    Bytes super(56,0);super[0]=4;set32(super,4,2);super.replace(8,4,"00db");
    const auto hdrl=list("hdrl",list("strl",chunk("strh",stream)+chunk("strf",format)+chunk("indx",super)));
    Bytes whole;
    for(int i=0;i<2;++i){
        Bytes frame(16,0);
        // Two BGR pixels per row and two padding bytes. Positive height is bottom-up.
        frame[8]=char(128+i);frame[9]=char(64+i);frame[10]=char(32+i);
        Bytes standard(32,0);standard[0]=2;standard[3]=1;set32(standard,4,1);
        standard.replace(8,4,"00db");set32(standard,28,16);
        const auto segment=riff(i?"AVIX":"AVI ",(i?Bytes{}:hdrl)+list("movi",chunk("00db",frame))+chunk("ix00",standard));
        whole+=segment;
    }
    int cursor=0;
    for(int i=0;i<2;++i){
        const int movie=whole.indexOf("movi",cursor);const int index=whole.indexOf("ix00",movie);
        const int superPos=whole.indexOf("indx")+32+16*i;
        set64(whole,superPos,index);set32(whole,superPos+8,40);set32(whole,superPos+12,1);
        set64(whole,index+20,movie+12);
        cursor=index+40;
    }
    return whole;
}
void check(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
void write(const QString& p,const Bytes& bytes){QFile f(p);check(f.open(QIODevice::WriteOnly)&&f.write(bytes)==bytes.size(),"fixture write");}
}
int main(){
    try{
        QTemporaryDir dir;check(dir.isValid(),"temporary directory");
        const auto p=dir.filePath("segments.avi");auto bytes=fixture();write(p,bytes);
        {
            sms::SerReader avi(p.toStdWString());
            check(avi.info.format=="OpenDML AVI"&&avi.info.frames==2&&avi.info.nominalFps==30,"index or frame rate");
            for(int i:{1,0,1}){
                const auto frame=avi.frame(i);
                check(frame.w==2&&frame.h==2&&frame.c==3&&frame.at(0,0,0)==(32+i)/255.f&&
                    frame.at(0,0,2)==(128+i)/255.f&&frame.at(0,1,0)==0,"segment addressing, BGR, row stride or orientation");
            }
        }
        const int last=bytes.lastIndexOf("ix00");set64(bytes,last+20,0xffffffffffffffffULL);
        const auto invalid=dir.filePath("invalid.avi");write(invalid,bytes);
        auto index=sms::IndexedAvi::open(invalid.toStdWString());std::vector<uint8_t> result;bool failed=false;
        try{index->readFrame(1,result);}catch(const std::exception&){failed=true;}
        check(failed,"invalid index accepted");
        std::cout<<"Cross-segment reads and invalid OpenDML offset verified\n";return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
