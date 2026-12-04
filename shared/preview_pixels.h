#pragma once
#include "core.h"
#include <QImage>
#include <algorithm>
#include <cmath>
#include <stdexcept>

inline QImage previewPixels(const sms::Image& image,QSize size){
    QImage bitmap(size,QImage::Format_RGB888);
    if(bitmap.isNull())throw std::runtime_error("Cannot allocate preview");
    std::vector<int> offsets(size.width());
    for(int x=0;x<size.width();++x)offsets[x]=int(qint64(x)*image.w/size.width())*image.c;
    const auto byte=[](float value){return uchar(std::lround(255*std::clamp(value,0.f,1.f)));};
    for(int y=0;y<size.height();++y){
        auto* row=bitmap.scanLine(y);
        const auto* source=&image.p[size_t(qint64(y)*image.h/size.height())*image.w*image.c];
        for(int x=0;x<size.width();++x){
            const auto* pixel=source+offsets[x];
            row[x*3]=byte(pixel[0]);row[x*3+1]=image.c==1?row[x*3]:byte(pixel[1]);
            row[x*3+2]=image.c==1?row[x*3]:byte(pixel[2]);
        }
    }
    return bitmap;
}
