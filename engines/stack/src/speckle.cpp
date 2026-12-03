#include "core.h"
#include <numeric>
#include <omp.h>
#include <exception>
namespace sms {
static Complex unit(Complex z){float a=std::abs(z);return a>1e-16f?z/a:Complex(1,0);}
Image speckleReconstruct(const std::vector<Image>& frames,const Options& opt,Progress progress,std::atomic<bool>* cancel){
    if(frames.size()<2)throw std::runtime_error("Speckle reconstruction needs at least two frames");
    int w=frames[0].w,h=frames[0].h,c=frames[0].c;
    for(auto& im:frames)if(im.w!=w||im.h!=h||im.c!=c)throw std::runtime_error("Speckle frame dimensions differ");
    // Overlapping isoplanatic tiles, extended-object Knox-Thompson cross spectra.
    int tile=128,step=64;Image output(w,h,c),weights(w,h);
    std::vector<int> xs,ys;for(int x=0;x<w;x+=step)xs.push_back(x);for(int y=0;y<h;y+=step)ys.push_back(y);
    std::vector<float> win(tile*tile),tapers(tile*tile);std::vector<int> outerIndices;
    for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x;win[i]=float(std::sin(pi*(x+.5)/tile)*std::sin(pi*(y+.5)/tile));
        float r=std::hypot(float(std::min(x,tile-x)),float(std::min(y,tile-y)))/(tile*.5f);if(r>.85f)outerIndices.push_back(i);
        float q=r/opt.speckleCutoff,q2=q*q,q4=q2*q2;tapers[i]=1.f/(1.f+q4*q4*q4);}
    // Tiles include a half-tile margin using mirrored extension, so all image edges are covered.
    auto reflect=[](int x,int n){while(x<0||x>=n)x=x<0?-x-1:2*n-x-1;return x;};
    int completed=0,total=int(xs.size()*ys.size());std::exception_ptr failure;std::atomic<bool> failed=false;
    // Four checkerboard passes: tiles in one pass never overlap. Shared output
    // therefore needs no atomics or per-thread full-frame accumulation buffers.
    for(int pass=0;pass<4;++pass){
    #pragma omp parallel for schedule(dynamic)
    for(int index=0;index<total;++index){int xi=index%int(xs.size()),yi=index/int(xs.size());if((xi%2)+2*(yi%2)!=pass)continue;
      if(failed||(cancel&&cancel->load()))continue;
      try{
        int ox=xs[xi]-tile/2,oy=ys[yi]-tile/2;int xmap[128],ymap[128];
        for(int x=0;x<tile;++x)xmap[x]=reflect(ox+x,w);for(int y=0;y<tile;++y)ymap[y]=reflect(oy+y,h);
        for(int ch=0;ch<c;++ch){size_t size=size_t(tile)*tile;std::vector<Complex> avg(size),cx(size),cy(size);std::vector<float> power(size);double tileMean=0;
            std::vector<Complex> f(size);
            for(const auto& frame:frames){double dc=0;
                for(int y=0;y<tile;++y)for(int x=0;x<tile;++x)dc+=frame.at(xmap[x],ymap[y],ch);dc/=size;tileMean+=dc/frames.size();
                for(int y=0;y<tile;++y)for(int x=0;x<tile;++x)f[y*tile+x]=float(frame.at(xmap[x],ymap[y],ch)-dc)*win[y*tile+x];
                fft2(f,tile,tile);float inv=1.f/float(frames.size());
                for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x,j=y*tile+(x+1)%tile,k=((y+1)%tile)*tile+x;avg[i]+=f[i]*inv;power[i]+=std::norm(f[i])*inv;cx[i]+=f[i]*std::conj(f[j])*inv;cy[i]+=f[i]*std::conj(f[k])*inv;}
            }
            std::vector<float> outer;outer.reserve(outerIndices.size());for(int i:outerIndices)outer.push_back(power[i]);
            auto mid=outer.begin()+outer.size()/2;std::nth_element(outer.begin(),mid,outer.end());float noise=*mid;
            std::vector<Complex> phase(size),next(size),coherentPhase(size),prior(size);
            float noiseMean=noise/float(frames.size());
            for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x,j=y*tile+(x+1)%tile,k=((y+1)%tile)*tile+x;phase[i]=coherentPhase[i]=unit(avg[i]);
                float wx=std::clamp(std::abs(cx[i])/std::sqrt(power[i]*power[j]+1e-20f),0.f,1.f),wy=std::clamp(std::abs(cy[i])/std::sqrt(power[i]*power[k]+1e-20f),0.f,1.f);
                cx[i]=wx*unit(cx[i]);cy[i]=wy*unit(cy[i]);float snr=std::norm(avg[i])/(noiseMean+1e-14f);prior[i]=(.25f+std::min(4.f,snr*.1f))*coherentPhase[i];}
            // Weighted phase synchronization. The coherent phase anchors low-SNR frequencies.
            for(int iteration=0;iteration<18;++iteration){
                for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x,l=y*tile+(x+tile-1)%tile,r=y*tile+(x+1)%tile,u=((y+tile-1)%tile)*tile+x,d=((y+1)%tile)*tile+x;
                    Complex sum=prior[i]+cx[i]*phase[r]+std::conj(cx[l])*phase[l]+cy[i]*phase[d]+std::conj(cy[u])*phase[u];next[i]=unit(sum);}
                phase.swap(next);
            }
            std::vector<Complex> reconstructed(size);
            float amplitudeNoise=std::sqrt(noiseMean);
            for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x;
                float coherent=std::abs(avg[i]),amplitude=std::sqrt(std::max(0.f,power[i]-noise));
                // Without a measured STF, use a conservative bounded empirical amplitude estimate.
                float gain=std::clamp(amplitude/(coherent+amplitudeNoise+1e-12f),1.f,opt.speckleMaxGain),taper=tapers[i];
                reconstructed[i]=coherent*(1+(gain-1)*taper)*unit((1-taper)*coherentPhase[i]+taper*phase[i]);
            }
            // Enforce conjugate symmetry, keeping the reconstruction strictly real.
            for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int i=y*tile+x,j=((tile-y)%tile)*tile+(tile-x)%tile;if(i<=j){Complex z=.5f*(reconstructed[i]+std::conj(reconstructed[j]));reconstructed[i]=z;reconstructed[j]=std::conj(z);}}
            fft2(reconstructed,tile,tile,true);
            for(int y=0;y<tile;++y)for(int x=0;x<tile;++x){int xx=ox+x,yy=oy+y;if(xx<0||yy<0||xx>=w||yy>=h)continue;int i=y*tile+x;float wt=win[i]*win[i];float value=reconstructed[i].real()/std::max(.01f,win[i])+float(tileMean);output.at(xx,yy,ch)+=value*wt;if(ch==0)weights.at(xx,yy)+=wt;}
        }
        #pragma omp critical(sms_speckle_progress)
        {++completed;if(progress&&(completed%8==0||completed==total))progress("Knox-Thompson tiles",completed,total);}
      }catch(...){
        #pragma omp critical(sms_speckle_error)
        {if(!failure)failure=std::current_exception();}
        failed=true;
      }
    }
    if(failure)std::rethrow_exception(failure);if(cancel&&cancel->load())throw std::runtime_error("Cancelled");
    }
    for(int y=0;y<h;++y)for(int x=0;x<w;++x)for(int ch=0;ch<c;++ch)output.at(x,y,ch)=std::max(0.f,output.at(x,y,ch)/std::max(1e-8f,weights.at(x,y)));
    return output;
}
}
