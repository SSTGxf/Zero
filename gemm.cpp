#define NOMINMAX
#include <windows.h>
#include <immintrin.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <string>
#include <barrier>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <thread>
#include <vector>

using namespace std;
namespace {
using Mask = DWORD_PTR;
using Clock = chrono::steady_clock;
constexpr int MR=6, NR=16, KC=256, MC=132;
struct alignas(64) Panel { float x[NR]; };

// Packed B is shared. The innermost loop reuses each A broadcast twice.
void tile(const float* a,const Panel* b,int depth,float* c,int stride,bool add) {
    __m256 lo[MR],hi[MR];
    for (int i=0;i<MR;i++) {
        lo[i]=add ? _mm256_loadu_ps(c+i*stride) : _mm256_setzero_ps();
        hi[i]=add ? _mm256_loadu_ps(c+i*stride+8) : _mm256_setzero_ps();
    }
    for (int k=0;k<depth;k++,a+=MR) {
        auto x=_mm256_load_ps(b[k].x);
        auto y=_mm256_load_ps(b[k].x+8);
#define ROW(i) { auto v=_mm256_broadcast_ss(a+i); \
    lo[i]=_mm256_fmadd_ps(v,x,lo[i]); hi[i]=_mm256_fmadd_ps(v,y,hi[i]); }
        ROW(0) ROW(1) ROW(2) ROW(3) ROW(4) ROW(5)
#undef ROW
    }
    for (int i=0;i<MR;i++) {
        _mm256_storeu_ps(c+i*stride,lo[i]);
        _mm256_storeu_ps(c+i*stride+8,hi[i]);
    }
}

struct Problem {
    int m,n,k,ld,rows;
    vector<float> a,b,c;
    vector<Panel> packed;
    vector<double> ref;
    double reference_ms;
    Problem(int M,int N,int K):m(M),n(N),k(K),ld((n+NR-1)/NR*NR),rows((m+MR-1)/MR),
        a(rows*MR*k),b(k*ld),c(rows*MR*ld),packed(ld/NR*k),ref(m*n) {
        mt19937 rng(3800);
        auto value=[&] { return float(int(rng()%20001)-10000)/10000.f; };
        for (int i=0;i<m*k;i++) a[i]=value();
        for (int i=0;i<k;i++) for (int j=0;j<n;j++) b[i*ld+j]=value();
        auto start=Clock::now();
        for (int i=0;i<m;i++) for (int p=0;p<k;p++) {
            double v=a[i*k+p];
            for (int j=0;j<n;j++) ref[i*n+j]+=v*b[p*ld+j];
        }
        reference_ms=chrono::duration<double,milli>(Clock::now()-start).count();
    }
    void pack(int id,int count) {
        for (int p0=k*id/count;p0<k*(id+1)/count;p0+=16)
            for (int j=0;j<ld/NR;j++)
                for (int p=p0;p<min(p0+16,k*(id+1)/count);p++)
                    copy_n(&b[p*ld+j*NR],NR,packed[j*k+p].x);
    }
    void multiply(int id,int count) {
        alignas(64) float buf[MC*KC];
        int end=rows*(id+1)/count;
        for (int r=rows*id/count;r<end;r+=MC/MR) {
            int limit=min(end-r,MC/MR);
            for (int p=0;p<k;p+=KC) {
                int depth=min(k-p,KC);
                for (int t=0;t<limit;t++) for (int q=0;q<depth;q++)
                    for (int i=0;i<MR;i++)
                        buf[(t*depth+q)*MR+i]=a[((r+t)*MR+i)*k+p+q];
                for (int j=0;j<ld/NR;j++) for (int t=0;t<limit;t++)
                    tile(buf+t*depth*MR,&packed[j*k+p],depth,
                         &c[(r+t)*MR*ld+j*NR],ld,p!=0);
            }
        }
    }
    double verify() const {
        double worst=0;
        for (int i=0;i<m;i++) for (int j=0;j<n;j++) {
            double expected=ref[i*n+j],err=abs(c[i*ld+j]-expected);
            if (!isfinite(err) || err>0.0001+0.00001*abs(expected))
                throw runtime_error("GEMM mismatch at "+to_string(i)+","+to_string(j));
            worst=max(worst,err);
        }
        return worst;
    }
};

void measure(Problem& x,const vector<Mask>& masks,bool reuse) {
    int count=int(masks.size());
    // A fixed right operand can be packed once, e.g. for inference weights.
    fill(x.c.begin(),x.c.end(),NAN);
    fill(x.packed.begin(),x.packed.end(),Panel{});
    if (reuse) x.pack(0,1);
    barrier<> gate(count+1), ready(count);
    atomic<bool> ok=true,stop=false,launch=false;
    vector<jthread> pool;
    try {
        for (int id=0;id<count;id++) pool.emplace_back([&,id] {
            if (!SetThreadAffinityMask(GetCurrentThread(),masks[id])) ok=false;
            while (!launch.load()) {
                if (stop.load()) return;
                this_thread::yield();
            }
            for (;;) {
                gate.arrive_and_wait();
                if (stop) return;
                if (!reuse) {
                    x.pack(id,count);
                    ready.arrive_and_wait();
                }
                x.multiply(id,count);
                gate.arrive_and_wait();
            }
        });
    } catch (...) { stop=true; throw; }
    launch=true;
    auto run=[&] { gate.arrive_and_wait(); gate.arrive_and_wait(); };
    vector<double> rates;
    double worst=0,total=0;
    int reps=0;
    try {
        run();
        if (!ok) throw runtime_error("GEMM affinity failed");
        worst=x.verify();
        for (int trial=0;trial<7;trial++) {
            int calls=0;
            double seconds;
            auto start=Clock::now();
            do {
                run();
                calls++;
                seconds=chrono::duration<double>(Clock::now()-start).count();
            } while (seconds<0.15);
            total+=seconds;
            reps+=calls;
            rates.push_back(2e-9*x.m*x.n*x.k*calls/seconds);
            worst=max(worst,x.verify());
        }
    } catch (...) { stop=true; gate.arrive_and_wait(); throw; }
    stop=true;
    gate.arrive_and_wait();
    cout<<",\"trials_gflops\":[";
    for (size_t i=0;i<rates.size();i++) cout<<(i?",":"")<<rates[i];
    sort(rates.begin(),rates.end());
    cout<<"],\"median_gflops\":"<<rates[3]<<",\"sustained_gflops\":"<<2e-9*x.m*x.n*x.k*reps/total
        <<",\"calls\":"<<reps<<",\"seconds\":"<<setprecision(6)<<total
        <<",\"max_abs_error\":"<<setprecision(9)<<worst<<setprecision(2);
}
}

void gemm_report(const vector<Mask>& physical,const vector<Mask>& logical,bool test) {
    if (test) {
        for (auto shape: {array{1,1,1},array{6,16,7},array{13,31,193},array{137,65,401}}) {
            Problem x(shape[0],shape[1],shape[2]);
            for (int repeat=0;repeat<2;repeat++) {
                fill(x.c.begin(),x.c.end(),NAN);
                for (int i=0;i<3;i++) x.pack(i,3);
                for (int i=0;i<3;i++) x.multiply(i,3);
                x.verify();
            }
        }
        cout<<",\"gemm_tests\":4";
        return;
    }
    Problem x(1024,1024,1024);
    cout<<",\"gemm\":{\"size\":1024,\"reference_ms\":"<<x.reference_ms<<",\"runs\":[";
    bool comma=false;
    auto bench=[&](const vector<Mask>& masks,bool reuse=false) {
        cerr<<"GEMM 1024 x "<<masks.size()<<" workers "<<(reuse?"fixed B":"repack B")<<"\n";
        cout<<(comma?",":"")<<"{\"workers\":"<<masks.size();
        comma=true;
        cout<<",\"fixed_b\":"<<reuse;
        measure(x,masks,reuse);
        cout<<"}";
    };
    if (physical.size()>1) bench({physical.front()});
    if (physical.size()>4) bench(vector<Mask>(physical.begin(),physical.begin()+4));
    bench(physical);
    if (logical.size()>physical.size()) bench(logical);
    bench(physical,true);
    cout<<"]}";
}
