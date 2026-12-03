#include "core.h"
#include <omp.h>
#include <array>
namespace sms {
int nextPow2(int n){int r=1;while(r<n){if(r>32768)throw std::runtime_error("FFT dimension too large");r<<=1;}return r;}
void fft1(Complex* a,int n,bool inverse){
    if(n<1||(n&(n-1))||n>65536)throw std::runtime_error("Invalid FFT length");
    struct Plan {std::vector<int> reversed;std::vector<Complex> roots;};
    thread_local std::array<std::unique_ptr<Plan>,17> plans;
    int level=0;for(int m=n;m>1;m>>=1)++level;
    auto& cached=plans[level];
    if(!cached){cached=std::make_unique<Plan>();cached->reversed.resize(n);cached->roots.resize(n/2);
        for(int i=0;i<n;++i){int bits=i,reversed=0;for(int j=0;j<level;++j){reversed=(reversed<<1)|(bits&1);bits>>=1;}cached->reversed[i]=reversed;}
        for(int i=0;i<n/2;++i){double angle=-2*pi*i/n;cached->roots[i]={float(std::cos(angle)),float(std::sin(angle))};}}
    const auto& plan=*cached;
    for(int i=1;i<n;++i)if(i<plan.reversed[i])std::swap(a[i],a[plan.reversed[i]]);
    for(int len=2;len<=n;len<<=1){int rootStep=n/len;
        for(int i=0;i<n;i+=len)for(int j=0;j<len/2;++j){Complex root=plan.roots[j*rootStep];if(inverse)root=std::conj(root);Complex u=a[i+j],v=a[i+j+len/2]*root;a[i+j]=u+v;a[i+j+len/2]=u-v;}}
    if(inverse)for(int i=0;i<n;++i)a[i]/=float(n);
}
void fft2(std::vector<Complex>& a,int w,int h,bool inverse){
    if(w<1||h<1||(w&(w-1))||(h&(h-1))||a.size()!=size_t(w)*h)throw std::runtime_error("FFT requires power-of-two dimensions");
    if(w*h<=262144||omp_in_parallel()){
        for(int y=0;y<h;++y)fft1(a.data()+size_t(y)*w,w,inverse);
        std::vector<Complex> col(h);
        for(int x=0;x<w;++x){for(int y=0;y<h;++y)col[y]=a[size_t(y)*w+x];fft1(col.data(),h,inverse);for(int y=0;y<h;++y)a[size_t(y)*w+x]=col[y];}
        return;
    }
    #pragma omp parallel for if(w*h>262144 && !omp_in_parallel())
    for(int y=0;y<h;++y)fft1(a.data()+size_t(y)*w,w,inverse);
    #pragma omp parallel if(w*h>262144 && !omp_in_parallel())
    {
        std::vector<Complex> col(h);
        #pragma omp for
        for(int x=0;x<w;++x){for(int y=0;y<h;++y)col[y]=a[size_t(y)*w+x];fft1(col.data(),h,inverse);for(int y=0;y<h;++y)a[size_t(y)*w+x]=col[y];}
    }
}
std::vector<Complex> spectrum(const Image& a,int w,int h,bool window){
    Image converted;const Image* g=&a;if(a.c!=1){converted=gray(a);g=&converted;}
    std::vector<Complex> f(size_t(w)*h);double avg=window?mean(*g):0;
    std::vector<float> wx(g->w,1),wy(g->h,1);
    if(window){for(int x=0;x<g->w;++x)wx[x]=float(.5-.5*std::cos(2*pi*x/std::max(1,g->w-1)));for(int y=0;y<g->h;++y)wy[y]=float(.5-.5*std::cos(2*pi*y/std::max(1,g->h-1)));}
    for(int y=0;y<std::min(h,g->h);++y)for(int x=0;x<std::min(w,g->w);++x)f[size_t(y)*w+x]=float(g->at(x,y)-avg)*wx[x]*wy[y];
    fft2(f,w,h);return f;
}
}
