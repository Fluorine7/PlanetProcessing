#pragma once
#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace sms {
// These cards describe the observation. Geometry, scaling and WCS cards do
// not survive arbitrary pixel processing and are generated separately.
struct Observation {
    uint64_t ticks=0;
    std::string basis,object;
    std::vector<std::string> cards;
};
bool isFitsPath(const std::filesystem::path&);
Observation readObservation(const std::filesystem::path&);
Observation observationFromCards(const std::map<std::string,std::string>&,
                                 std::vector<std::string> cards);
Observation referenceObservation(const Observation&,uint64_t ticks,const std::string& basis);
Observation spanObservation(const Observation& identity,uint64_t first,uint64_t last);
bool validUtcTicks(uint64_t ticks);
uint64_t parseUtc(const std::string& iso);
bool observationKeyword(const std::string&);
std::string utcString(uint64_t ticks);
}
