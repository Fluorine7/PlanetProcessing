#include "core.h"
#include <exception>
#include <omp.h>

namespace sms {
// Independent implementation inspired by Fourier Burst Accumulation
// (Delbracio & Sapiro, CVPR 2015), with conservative signal/noise gating.
Image fourierReconstruct(const std::vector<Image>& frames,const Options& opt,Progress progress,std::atomic<bool>* cancel){
    if(frames.size()<2)throw std::runtime_error("Fourier accumulation needs at least two frames");
    const int w=frames.front().w,h=frames.front().h,c=frames.front().c;
    if(w<1||h<1||(c!=1&&c!=3)||!std::isfinite(opt.fourierPower)||opt.fourierPower<0||opt.fourierPower>16)throw std::runtime_error("Invalid Fourier accumulation input");
    for(const auto& im:frames)if(im.w!=w||im.h!=h||im.c!=c)throw std::runtime_error("Fourier frame dimensions differ");
    constexpr int tile=128,step=64,size=tile*tile;
    Image output(w,h,c),weights(w,h);
    std::vector<float> window(size),taper(size);std::vector<int> outer;
    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x;window[i]=float(std::sin(pi*(x+.5)/tile)*std::sin(pi*(y+.5)/tile));
        float radius=std::hypot(float(std::min(x,tile-x)),float(std::min(y,tile-y)))/(tile*.5f),q=radius/.75f,q2=q*q,q4=q2*q2;
        taper[i]=1/(1+q4*q4*q4);if(radius>.85f)outer.push_back(i);
    }
    auto reflect=[](int x,int n){while(x<0||x>=n)x=x<0?-x-1:2*n-x-1;return x;};
    const int nx=(w+step-1)/step,ny=(h+step-1)/step,total=nx*ny;
    int done=0;std::exception_ptr failure;std::atomic<bool> failed=false;
    for(int pass=0;pass<4;++pass){
        #pragma omp parallel for schedule(dynamic)
        for(int index=0;index<total;++index){int tx=index%nx,ty=index/nx;if(tx%2+2*(ty%2)!=pass||failed||(cancel&&cancel->load()))continue;
            try{
                int ox=tx*step-tile/2,oy=ty*step-tile/2,xmap[tile],ymap[tile];
                for(int x=0;x<tile;++x)xmap[x]=reflect(ox+x,w);for(int y=0;y<tile;++y)ymap[y]=reflect(oy+y,h);
                std::vector<Complex> f(size_t(size)*c),average(f.size()),weighted(f.size());
                std::vector<float> amplitude(size),temporary(size),smoothed(size),maxAmplitude(size),sumWeight(size),sumSquaredWeight(size),power(size);
                double dc[3]{};const float inv=1.f/float(frames.size());
                for(const auto& frame:frames){
                    if(cancel&&cancel->load())throw std::runtime_error("Cancelled");
                    double localMean[3]{};
                    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x)for(int ch=0;ch<c;++ch)localMean[ch]+=frame.at(xmap[x],ymap[y],ch)/double(size);
                    for(int ch=0;ch<c;++ch){dc[ch]+=localMean[ch]*inv;
                        for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x;f[size_t(ch)*size+i]=float(frame.at(xmap[x],ymap[y],ch)-localMean[ch])*window[i];}
                        // fft2 accepts an owning vector; reuse one tile for each channel.
                        std::vector<Complex> plane(f.begin()+size_t(ch)*size,f.begin()+size_t(ch+1)*size);fft2(plane,tile,tile);
                        std::copy(plane.begin(),plane.end(),f.begin()+size_t(ch)*size);
                    }
                    for(int i=0;i<size;++i){Complex l=c==1?f[i]:.2126f*f[i]+.7152f*f[size+i]+.0722f*f[2*size+i];power[i]+=std::norm(l)*inv;amplitude[i]=std::abs(l);}
                    // Circular binomial smoothing prevents individual noise spikes
                    // from receiving an independent maximum-selection advantage.
                    constexpr float kernel[]{1.f/16,4.f/16,6.f/16,4.f/16,1.f/16};
                    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){float v=0;for(int k=-2;k<=2;++k)v+=kernel[k+2]*amplitude[y*tile+(x+k+tile)%tile];temporary[y*tile+x]=v;}
                    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){float v=0;for(int k=-2;k<=2;++k)v+=kernel[k+2]*temporary[((y+k+tile)%tile)*tile+x];smoothed[y*tile+x]=v;}
                    for(int i=0;i<size;++i){float scale=std::max(maxAmplitude[i],smoothed[i]),a=0,b=0;
                        if(opt.fourierPower==0){a=1;b=1;}else if(scale>1e-20f){a=std::pow(maxAmplitude[i]/scale,opt.fourierPower);b=std::pow(smoothed[i]/scale,opt.fourierPower);}
                        maxAmplitude[i]=scale;sumWeight[i]=a*sumWeight[i]+b;sumSquaredWeight[i]=a*a*sumSquaredWeight[i]+b*b;
                        for(int ch=0;ch<c;++ch){int j=ch*size+i;average[j]+=f[j]*inv;weighted[j]=a*weighted[j]+b*f[j];}
                    }
                }
                std::vector<float> outerPower;outerPower.reserve(outer.size());for(int i:outer)outerPower.push_back(power[i]);
                auto middle=outerPower.begin()+outerPower.size()/2;std::nth_element(outerPower.begin(),middle,outerPower.end());
                const float noiseOfMean=*middle*inv;std::vector<float> reliability(size);
                for(int i=0;i<size;++i){Complex l=c==1?average[i]:.2126f*average[i]+.7152f*average[size+i]+.0722f*average[2*size+i];float signal=std::norm(l);
                    float snr=std::max(0.f,signal-noiseOfMean)/(signal+4*noiseOfMean+1e-20f);
                    float effective=sumWeight[i]*sumWeight[i]/std::max(sumSquaredWeight[i],1e-20f);
                    reliability[i]=snr*taper[i]*std::min(1.f,effective/(.5f*float(frames.size())));
                }
                for(int ch=0;ch<c;++ch){std::vector<Complex> plane(size);
                    for(int i=0;i<size;++i){Complex base=average[ch*size+i],value=sumWeight[i]>1e-20f?weighted[ch*size+i]/sumWeight[i]:base;plane[i]=base+reliability[i]*(value-base);}
                    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x,j=((tile-y)%tile)*tile+(tile-x)%tile;if(i<=j){Complex z=.5f*(plane[i]+std::conj(plane[j]));plane[i]=z;plane[j]=std::conj(z);}}
                    fft2(plane,tile,tile,true);
                    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int xx=ox+x,yy=oy+y;if(xx<0||yy<0||xx>=w||yy>=h)continue;int i=y*tile+x;float weight=window[i]*window[i];output.at(xx,yy,ch)+=(plane[i].real()/std::max(.00001f,window[i])+float(dc[ch]))*weight;if(ch==0)weights.at(xx,yy)+=weight;}
                }
                #pragma omp critical(sms_fourier_progress)
                {++done;if(progress&&(done%8==0||done==total))progress("Local Fourier accumulation tiles",done,total);}
            }catch(...){
                #pragma omp critical(sms_fourier_failure)
                {if(!failure)failure=std::current_exception();}failed=true;
            }
        }
        if(failure)std::rethrow_exception(failure);if(cancel&&cancel->load())throw std::runtime_error("Cancelled");
    }
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)for(int ch=0;ch<c;++ch)output.at(x,y,ch)/=std::max(1e-12f,weights.at(x,y));
    return output;
}
}
