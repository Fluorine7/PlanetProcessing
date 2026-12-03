#pragma once
#include "core.h"
#include <QFileInfo>
#include <numeric>

// Single-recording original engines require a file. Use the same frame order
// and decoding as the workbench sequence viewer for a directory input.
inline QString originalRecording(const QString& input,const QString& joined){
    const QFileInfo file(input);
    if(!file.isDir()&&file.suffix().compare("smslist",Qt::CaseInsensitive)!=0)return input;
    sms::SerReader reader(input.toStdWString());
    std::vector<uint32_t> frames(reader.info.frames);
    std::iota(frames.begin(),frames.end(),uint32_t{0});
    reader.exportSer(joined.toStdWString(),frames);
    return joined;
}
