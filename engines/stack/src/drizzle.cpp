#include "core.h"
#include <numeric>
#include <stdexcept>

namespace sms {
DrizzleKernel parseDrizzleKernel(std::string_view name){
    if(name=="legacy")return DrizzleKernel::Legacy;
    if(name=="auto-gaussian")return DrizzleKernel::AutoGaussian;
    if(name=="auto-square")return DrizzleKernel::AutoSquare;
    if(name=="gaussian")return DrizzleKernel::Gaussian;
    if(name=="square")return DrizzleKernel::Square;
    throw std::runtime_error("Unknown Drizzle kernel");
}
std::string_view drizzleKernelName(DrizzleKernel kernel){
    switch(kernel){
    case DrizzleKernel::AutoGaussian:return "auto-gaussian";
    case DrizzleKernel::AutoSquare:return "auto-square";
    case DrizzleKernel::Gaussian:return "gaussian";
    case DrizzleKernel::Square:return "square";
    default:return "legacy";
    }
}
bool gaussianDrizzle(DrizzleKernel kernel){
    return kernel==DrizzleKernel::Gaussian||kernel==DrizzleKernel::AutoGaussian;
}

// Port of AstroDrizzle Studio's phase-coverage simulation. Evaluate one
// periodic unit cell, with period two for the sparsest Bayer channels.
// See THIRD_PARTY.md and licenses/AstroDrizzle-Studio-MIT.txt.
DrizzleProfile drizzleProfile(DrizzleKernel kernel,double sigma,double pixfrac,double scale,bool bayer,
                              std::span<const Shift> shifts,const std::atomic<bool>* cancelled,bool rotated){
    const bool gaussian=gaussianDrizzle(kernel);
    const bool automatic=kernel==DrizzleKernel::AutoGaussian||kernel==DrizzleKernel::AutoSquare;
    DrizzleProfile profile{gaussian,gaussian?sigma:pixfrac,0,0};
    if(shifts.empty())return profile;

    const double period=bayer?2.:1.;
    const int size=std::clamp(int(std::nearbyint(period*scale*2)),4,16);
    const size_t n=std::min<size_t>(600,shifts.size());
    std::vector<double> dx(n*size),dy(n*size);
    auto wrap=[period](double delta){return delta-period*std::floor(delta/period+.5);};
    for(size_t i=0;i<n;++i){
        const auto& shift=shifts[n==1?0:i*(shifts.size()-1)/(n-1)];
        for(int j=0;j<size;++j){
            const double center=(j+.5)*period/size;
            dx[i*size+j]=wrap(center-shift.x);
            dy[i*size+j]=wrap(center-shift.y);
        }
    }
    auto evaluate=[&](double parameter){
        if(cancelled&&cancelled->load())throw std::runtime_error("Cancelled");
        std::array<double,256> coverage{};
        const double halfOutput=.5/scale, halfDrop=.5*parameter;
        const double radius=gaussian?2.5*parameter:halfDrop+halfOutput;
        const int wraps=int(std::ceil((radius+.5*period)/period));
        const double invVariance=.5/(parameter*parameter);
        auto axisWeight=[&](double distance){
            double weight=0;
            for(int offset=-wraps;offset<=wraps;++offset){
                const double d=distance+offset*period;
                if(gaussian){
                    if(std::abs(d)<=radius)weight+=std::exp(-d*d*invVariance);
                }else{
                    weight+=std::max(0.,std::min(halfDrop,d+halfOutput)-std::max(-halfDrop,d-halfOutput));
                }
            }
            return weight;
        };
        for(size_t i=0;i<n;++i){
            // Match astroDrops: only the rotated Gaussian uses a radial cutoff.
            if(gaussian&&rotated){
                for(int y=0;y<size;++y)for(int oy=-wraps;oy<=wraps;++oy){
                    const double vy=dy[i*size+y]+oy*period;
                    if(std::abs(vy)>radius)continue;
                    for(int x=0;x<size;++x)for(int ox=-wraps;ox<=wraps;++ox){
                        const double vx=dx[i*size+x]+ox*period;
                        const double r2=vx*vx+vy*vy;
                        if(r2<=radius*radius)coverage[y*size+x]+=std::exp(-r2*invVariance);
                    }
                }
            }else{
                std::array<double,16> wx{},wy{};
                for(int j=0;j<size;++j){
                    wx[j]=axisWeight(dx[i*size+j]);
                    wy[j]=axisWeight(dy[i*size+j]);
                }
                for(int y=0;y<size;++y)for(int x=0;x<size;++x)coverage[y*size+x]+=wy[y]*wx[x];
            }
        }
        const auto end=coverage.begin()+size*size;
        const double mean=std::accumulate(coverage.begin(),end,0.)/(size*size);
        if(mean<=1e-12)return DrizzleProfile{gaussian,parameter,9.99,0};
        double variance=0;
        for(auto i=coverage.begin();i!=end;++i)variance+=(*i-mean)*(*i-mean);
        return DrizzleProfile{gaussian,parameter,std::sqrt(variance/(size*size))/mean,
                              *std::min_element(coverage.begin(),end)/mean};
    };
    if(!automatic)return evaluate(profile.parameter);
    constexpr double sigmas[]{.30,.35,.40,.45,.50,.55,.60,.70,.80,.95};
    constexpr double widths[]{.55,.60,.65,.70,.75,.80,.85,.90,.95,1.,1.15};
    const double floor=gaussian?(scale>=2.5?(bayer?.40:.35):bayer&&scale>=1.8?.35:.30)
                               :(scale>=2.5?.75:bayer&&scale>=1.8?.60:.55);
    for(const double candidate:gaussian?std::span<const double>(sigmas):std::span<const double>(widths)){
        if(candidate<floor)continue;
        profile=evaluate(candidate);
        if(profile.minimumRelativeWeight>=(gaussian?.25:.20)&&profile.weightCv<=(gaussian?.13:.21))break;
    }
    return profile;
}
}
