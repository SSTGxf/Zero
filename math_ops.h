#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <immintrin.h>
#include <stdexcept>

// Contiguous, row-major inputs. Use separate output buffers.
namespace zero {
inline float dot(const float* a,const float* b,int n) {
    __m256 sum=_mm256_setzero_ps();
    int i=0;
    for (;i+8<=n;i+=8)
        sum=_mm256_fmadd_ps(_mm256_loadu_ps(a+i),_mm256_loadu_ps(b+i),sum);
    alignas(32) float lanes[8];
    _mm256_store_ps(lanes,sum);
    float s=0;
    for (float v:lanes) s+=v;
    for (;i<n;i++) s+=a[i]*b[i];
    return s;
}
inline void gemv(const float* a,const float* x,float* y,int m,int n) {
    for(int r=0;r<m;r++) y[r]=dot(a+r*n,x,n);
}
inline void transform(const float* mat,const float* v,float* out) { gemv(mat,v,out,4,4); }
inline void cross(const float* a,const float* b,float* c) {
    for (int i=0;i<3;i++) c[i]=a[(i+1)%3]*b[(i+2)%3]-a[(i+2)%3]*b[(i+1)%3];
}
inline bool normalize(float* v,int n) {
    float length=std::sqrt(dot(v,v,n));
    if (!(length>0) || !std::isfinite(length)) return false;
    for (int i=0;i<n;i++) v[i]/=length;
    return true;
}
inline void transpose(const float* a,float* b,int m,int n) {
    for(int r=0;r<m;r++) for(int j=0;j<n;j++) b[j*m+r]=a[r*n+j];
}
inline auto bounds(const float* x,int n) {
    if(n<=0) throw std::invalid_argument("empty input");
    auto p=std::minmax_element(x,x+n);
    return std::pair<float,float>{*p.first,*p.second};
}
inline int64_t dot_i8(const int8_t* a,const int8_t* b,int n) {
    int64_t sum=0;
    for(int i=0;i<n;i++) sum+=int(a[i])*b[i];
    return sum;
}
inline uint16_t half(float v) {
    return uint16_t(_mm_extract_epi16(_mm_cvtps_ph(_mm_set_ss(v),0),0));
}
inline float expand(uint16_t v) { return _mm_cvtss_f32(_mm_cvtph_ps(_mm_cvtsi32_si128(v))); }

inline bool test_math() {
    float a[]={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16},b[]={1,0,0,0},c[16]{};
    auto check=[](bool ok){ if(!ok) throw std::runtime_error("Vector operation mismatch"); };
    check(dot(a,a,9)==285);
    gemv(a,b,c,2,3);
    check(c[0]==1 && c[1]==4);
    transform(a,b,c);
    check(c[2]==9 && c[3]==13);
    cross(a,b,c);
    check(c[0]==0 && c[1]==3 && c[2]==-2);
    check(normalize(c,3) && std::abs(dot(c,c,3)-1)<1e-6f);
    float z[3]{};
    check(!normalize(z,3));
    transpose(a,c,2,3);
    check(c[1]==4 && c[4]==3 && bounds(c,6)==std::pair{1.f,6.f});
    int8_t bytes[]={-128,127,1};
    check(dot_i8(bytes,bytes,3)==32514);
    int regs[4];
    __cpuid(regs,1);
    bool f16=(regs[2]&(1<<29))!=0;
    if(f16) check(half(1.f)==0x3c00 && expand(half(-2.5f))==-2.5f);
    return f16;
}
}
