#pragma once
#include "core.h"

namespace sms {
int recordingClipCount(const SerInfo&,const Options&);
Options recordingClip(const SerInfo&,const Options&,int index);
std::wstring renderOutputName(const std::wstring&,const SerInfo&,const Options&,const Analysis&,int count,float percent,bool sharpened);
uint32_t exportForDeTeCt(const SerReader&,const Options&,const fs::path& program,const fs::path& directory,std::atomic<bool>* cancel=nullptr);
std::vector<uint32_t> bestFrameIndices(const Analysis&,int count);
int requestedFrameCount(const Options&,const Analysis&);
void exportImages(Pipeline&,const fs::path&,const std::vector<uint32_t>&,
                  const Analysis* stabilized,Resampling,Progress={});
}
