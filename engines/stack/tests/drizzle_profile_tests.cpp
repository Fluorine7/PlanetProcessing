#include "core.h"
#include <iostream>

int main(){
    using namespace sms;
    const std::array<Shift,4> phases{{{0,0},{.75f,0},{0,.75f},{.75f,.75f}}};
    const auto profile=drizzleProfile(DrizzleKernel::AutoGaussian,.45,.8,2,true,phases,nullptr);
    std::cout<<"2x Bayer, no rotation: sigma="<<profile.parameter
             <<", coverage CV="<<profile.weightCv<<", minimum="<<profile.minimumRelativeWeight<<'\n';
    if(profile.parameter!=.60||profile.weightCv>.13||profile.minimumRelativeWeight<.25){
        std::cerr<<"Expected sigma 0.60 to meet the separable Gaussian coverage targets\n";
        return 1;
    }

    const auto rotated=drizzleProfile(DrizzleKernel::AutoGaussian,.45,.8,2,true,phases,nullptr,true);
    std::cout<<"2x Bayer, with rotation: sigma="<<rotated.parameter
             <<", coverage CV="<<rotated.weightCv<<", minimum="<<rotated.minimumRelativeWeight<<'\n';
    if(rotated.parameter!=.70||rotated.weightCv>.13||rotated.minimumRelativeWeight<.25){
        std::cerr<<"Expected sigma 0.70 for the radial Gaussian coverage targets\n";
        return 1;
    }
}
