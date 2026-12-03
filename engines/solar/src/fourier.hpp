#pragma once
#include <complex>
#include <vector>
namespace solar {
using Complex=std::complex<float>;
void fft2(std::vector<Complex>& data,int w,int h,bool inverse,bool parallel=true);
}
