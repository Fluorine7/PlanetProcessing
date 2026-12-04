#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string_view>

namespace pp {
// Writes a complete line to stderr, leaving the JSON result on stdout intact.
inline void workProgress(std::string_view stage, uint64_t done=0, uint64_t total=0) {
    static const bool structured=std::getenv("PP_PROGRESS_PROTOCOL")!=nullptr;
    static std::mutex lock;
    std::lock_guard guard(lock);
    if(structured)std::cerr<<"@pp-progress\t"<<done<<'\t'<<total<<'\t'<<stage<<'\n';
    else {
        std::cerr<<stage;
        if(total)std::cerr<<" "<<done<<"/"<<total;
        std::cerr<<'\n';
    }
}

inline bool progressSample(uint64_t done,uint64_t total) {
    return done==0||done==1||done==total||done%std::max<uint64_t>(8,total/300)==0;
}
}
