#pragma once
#include "core.h"

namespace sms {
struct As4Session {
    std::vector<fs::path> sources;
    Options options;
    std::vector<std::string> notices;
    Rect canvas;
    int anchorOffsetX=0,anchorOffsetY=0,anchorDivider=0;
    bool nativeCoordinates=false;
};
As4Session readAs4Session(const fs::path&);
void fitSessionToSource(As4Session&,const SerInfo&);
void writeAs4Session(const fs::path&,const SerInfo&,const Options&,const Analysis*);
}
