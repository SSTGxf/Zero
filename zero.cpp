#define NOMINMAX
#include <windows.h>
#include <intrin.h>
#include <algorithm>
#include <atomic>
#include <barrier>
#include <bit>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace std;
using Clock = chrono::steady_clock;
using Mask = DWORD_PTR;
bool vector_run(int iterations);

double elapsed(Clock::time_point start) {
    return chrono::duration<double>(Clock::now()-start).count();
}

struct Hardware {
    char name[49]{};
    bool avx2=false, fma=false, ymm=false;
    vector<Mask> cores, l3;
    vector<unsigned> sizes;
    Mask allowed=0;

    Hardware() {
        int r[4];
        __cpuid(r,0);
        int limit=r[0];
        __cpuid(r,1);
        fma=(r[2] & (1<<12))!=0;
        ymm=(r[2] & (1<<27)) && (r[2] & (1<<28)) && (_xgetbv(0)&6)==6;
        if (limit>=7) {
            __cpuidex(r,7,0);
            avx2=(r[1] & (1<<5))!=0;
        }
        __cpuid(r,int(0x80000000u));
        if (unsigned(r[0])>=0x80000004u)
            for (int i=0;i<3;i++) {
                __cpuid(r,int(0x80000002u)+i);
                memcpy(name+16*i,r,16);
            }
        Mask system;
        if (GetActiveProcessorGroupCount()!=1 || !GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system))
            throw runtime_error("Requires one processor group and a readable process mask");
        DWORD bytes=0;
        GetLogicalProcessorInformation(nullptr,&bytes);
        vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> info(bytes/sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
        if (!GetLogicalProcessorInformation(info.data(),&bytes)) throw runtime_error("Topology query failed");
        for (auto &x:info) {
            Mask mask=x.ProcessorMask & allowed;
            if (!mask) continue;
            if (x.Relationship==RelationProcessorCore) cores.push_back(mask);
            if (x.Relationship==RelationCache && x.Cache.Level==3) {
                l3.push_back(mask);
                sizes.push_back(x.Cache.Size/1024);
            }
        }
        sort(cores.begin(),cores.end());
        if (cores.empty()) throw runtime_error("No available cores");
    }
    bool ready() const { return avx2 && fma && ymm; }
};

double median(vector<double> x) {
    sort(x.begin(),x.end());
    return x.at(x.size()/2);
}
Mask first(Mask m) { return m & (~m+1); }
Mask bind(Mask m) { return SetThreadAffinityMask(GetCurrentThread(),m); }

// One cache line travels from A to B and back per iteration.
double ping(Mask a, Mask b) {
    alignas(64) atomic<int> turn{0};
    constexpr int warm=1000, count=20000;
    atomic<bool> ok=true;
    barrier<> gate(2);
    auto old=bind(a);
    if (!old) throw runtime_error("Cannot bind main thread");
    thread peer([&] {
        ok.store(bind(b)!=0);
        gate.arrive_and_wait();
        for (int i=0;i<warm+count;i++) {
            while (turn.load(memory_order_acquire)!=1) _mm_pause();
            turn.store(0,memory_order_release);
        }
    });
    gate.arrive_and_wait();
    Clock::time_point start;
    for (int i=-warm;i<count;i++) {
        if (!i) start=Clock::now();
        turn.store(1,memory_order_release);
        while (turn.load(memory_order_acquire)!=0) _mm_pause();
    }
    double ns=elapsed(start)*1e9/count;
    peer.join();
    if (!bind(old) || !ok) throw runtime_error("Thread affinity failed");
    return ns;
}

struct alignas(64) Node { unsigned next; char padding[60]; };
static_assert(sizeof(Node)==64);
double chase(unsigned kib) {
    vector<Node> data(kib*16);
    vector<unsigned> order(data.size());
    iota(order.begin(),order.end(),0u);
    mt19937 rng(3800);
    shuffle(order.begin(),order.end(),rng);
    for (size_t i=0;i<order.size();i++)
        data[order[i]].next=order[(i+1)%order.size()];
    size_t steps=max(size_t(262144),data.size());
    unsigned p=0;
    vector<double> samples;
    for (int t=0;t<4;t++) {
        auto start=Clock::now();
        for (size_t i=0;i<steps;i++) p=data[p].next;
        double ns=elapsed(start)*1e9/double(steps);
        if (p!=0) throw runtime_error("Invalid pointer chain");
        if (t) samples.push_back(ns);
    }
    return median(samples);
}

double throughput(const vector<Mask>& workers) {
    constexpr int iterations=4000000;
    atomic<bool> ok=true;
    barrier<> gate(ptrdiff_t(workers.size()+1));
    vector<jthread> pool;
    for (auto m:workers) pool.emplace_back([&,m] {
        if (!bind(m) || !vector_run(10000)) ok=false;
        gate.arrive_and_wait();
        for (int i=0;i<5;i++) {
            gate.arrive_and_wait();
            if (!vector_run(iterations)) ok=false;
            gate.arrive_and_wait();
        }
    });
    gate.arrive_and_wait();
    vector<double> samples;
    for (int i=0;i<5;i++) {
        auto start=Clock::now();
        gate.arrive_and_wait();
        gate.arrive_and_wait();
        samples.push_back(double(workers.size())*iterations*12*8*2/elapsed(start)/1e9);
    }
    if (!ok) throw runtime_error("FMA validation or thread placement failed");
    return median(samples);
}

void schedule_report(const vector<Mask>&,const vector<Mask>&,const vector<Mask>&,const char*,int,char**);
void gemm_report(const vector<Mask>& physical,const vector<Mask>& logical,bool test);

int main(int argc,char** argv) try {
    string mode=argc==1 ? "--bench" : argv[1];
    bool scheduling=mode=="--schedule" || mode=="--stress" || mode=="--tune" || mode=="--compare";
    if (argc>5 || (!scheduling && (argc>2 || (mode!="--info" && mode!="--bench" && mode!="--gemm" && mode!="--test")))) {
        cerr<<"Usage: zero.exe [--info|--test|--bench|--gemm|--tune|--schedule|--stress|--compare] [adaptive|dedicated|performance|balanced|gaming|1..16] [fixed|repack] [size]\n";
        return 2;
    }
    Hardware h;
    vector<Mask> physical, logical;
    cout<<fixed<<setprecision(2)<<boolalpha;
    cout<<"{\"version\":\"0.3.1\",\"cpu\":\"";
    for (unsigned char c:h.name) if (c>=32 && c<127 && c!='"' && c!='\\') cout<<char(c);
    cout<<"\",\"avx2\":"<<h.avx2<<",\"fma\":"<<h.fma<<",\"os_ymm\":"<<h.ymm
        <<",\"threads\":"<<popcount(h.allowed)<<",\"core_masks\":[";
    Mask seen=0;
    for (Mask m:h.cores) {
        if (seen&m) throw runtime_error("Overlapping core masks");
        seen|=m;
        cout<<(physical.empty()?"":",")<<m;
        physical.push_back(first(m));
        for (;m;m&=m-1) logical.push_back(first(m));
    }
    if (seen!=h.allowed) throw runtime_error("Incomplete topology");
    cout<<"],\"l3\":[";
    for (size_t i=0;i<h.l3.size();i++)
        cout<<(i?",":"")<<"{\"mask\":"<<h.l3[i]<<",\"KiB\":"<<h.sizes[i]<<"}";
    cout<<"]";
    if (mode=="--test") {
        if (median({9,1,3})!=3 || first(12)!=4 || (h.ready() && !vector_run(1000)))
            throw runtime_error("Self-test failed");
        cout<<",\"self_test\":true";
    }
    if (mode=="--gemm" || mode=="--test") {
        if (h.ready()) gemm_report(physical,logical,mode=="--test");
        else cout<<",\"gemm\":null";
    }
    if (scheduling || mode=="--test") {
        if (h.ready()) schedule_report(physical,logical,h.l3,h.name,argc,argv);
        else if(scheduling) throw runtime_error("Scheduler requires AVX2, FMA and YMM");
    }
    if (mode=="--bench") {
        cerr<<"Timing physical core pairs...\n";
        cout<<",\"pairs\":[";
        bool comma=false;
        for (size_t i=0;i<physical.size();i++) for (size_t j=i+1;j<physical.size();j++) {
            Mask a=physical[i], b=physical[j];
            vector<double> samples;
            for (int t=0;t<5;t++) samples.push_back(ping(a,b));
            cout<<(comma?",":"")<<"{\"a\":"<<countr_zero(a)<<",\"b\":"<<countr_zero(b)
                <<",\"round_trip_ns\":"<<median(samples)<<"}";
            comma=true;
        }
        cerr<<"Measuring dependent loads...\n";
        cout<<"],\"loads\":[";
        auto old=bind(physical.front());
        if (!old) throw runtime_error("Cannot pin memory probe");
        for (unsigned k:{16,256,4096,16384,65536})
            cout<<(k==16?"":",")<<"{\"KiB\":"<<k<<",\"ns\":"<<chase(k)<<"}";
        if (!bind(old)) throw runtime_error("Cannot restore affinity");
        cout<<"],\"fp32_gflops\":";
        if (h.ready()) {
            cerr<<"Validating and timing FP32 FMA...\n";
            cout<<"{\"single\":"<<throughput({physical.front()})
                <<",\"physical\":"<<throughput(physical)<<",\"logical\":"<<throughput(logical)<<"}";
        } else cout<<"null";
    }
    cout<<"}\n";
    return 0;
} catch (const exception& e) {
    cerr<<"ZERO: "<<e.what()<<"\n";
    return 1;
}
