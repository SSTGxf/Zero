#pragma once
#include "math_ops.h"
#include <bit>
#include <fstream>
#include <numeric>
#include <sstream>

// The assembly path consumes complete groups of four K steps.
extern "C" void zero_panel(const float*,const float*,float*,int,int,int,int);
namespace orchestrator {
struct Config {
    int workers=1, kernel=0, kc=256, prefetch=0;
    bool spread=false, steal=false, local=false, spin=false;
    bool panel=false;
    bool operator==(const Config&) const = default;
};
constexpr int height[]={6,4,4,8,12,16}, width[]={16,16,24,8,8,4};
struct alignas(64) Lane {
    atomic<int> next{0};
    int first=0,end=0,group=0;
    size_t stolen=0,remote=0;
    double pack=0,compute=0,sync=0;
    char padding[8]{};
};
static_assert(sizeof(Lane)==64);
struct Topology {
    vector<Mask> cores,threads,l3;
    int group(Mask bit) const {
        for(int i=0;i<int(l3.size());i++) if(l3[i]&bit) return i;
        return 0;
    }
    vector<Mask> order(bool spread) const {
        vector<Mask> out=cores;
        stable_sort(out.begin(),out.end(),[&](Mask a,Mask b){return group(a)<group(b);});
        if(spread) {
            vector<Mask> interleaved;
            for(size_t pos=0;pos<cores.size();pos++)
                for(size_t g=0;g<max(size_t(1),l3.size());g++) {
                    size_t index=0;
                    for(auto m:out) if(group(m)==int(g) && index++==pos) interleaved.push_back(m);
                }
            out=interleaved;
        }
        for(auto m:threads) if(find(cores.begin(),cores.end(),m)==cores.end()) out.push_back(m);
        return out;
    }
};

template<int R,int W>
void micro(const float* a,const float* b,int depth,float* c,int stride,bool add) {
    constexpr int V=W/8;
    __m256 v[R][V];
    for(int i=0;i<R;i++) for(int j=0;j<V;j++)
        v[i][j]=add?_mm256_loadu_ps(c+i*stride+j*8):_mm256_setzero_ps();
    for(int q=0;q<depth;q++,a+=R,b+=W) {
        __m256 x[V];
        for(int j=0;j<V;j++) x[j]=_mm256_loadu_ps(b+j*8);
        for(int i=0;i<R;i++) {
            auto y=_mm256_broadcast_ss(a+i);
            for(int j=0;j<V;j++) v[i][j]=_mm256_fmadd_ps(y,x[j],v[i][j]);
        }
    }
    for(int i=0;i<R;i++) for(int j=0;j<V;j++) _mm256_storeu_ps(c+i*stride+j*8,v[i][j]);
}
void narrow(const float* a,const float* b,int depth,float* c,int stride,bool add) {
    __m128 v[16];
    for(int i=0;i<16;i++) v[i]=add?_mm_loadu_ps(c+i*stride):_mm_setzero_ps();
    for(int q=0;q<depth;q++,a+=16,b+=4)
        for(int i=0;i<16;i++) v[i]=_mm_fmadd_ps(_mm_set1_ps(a[i]),_mm_loadu_ps(b),v[i]);
    for(int i=0;i<16;i++) _mm_storeu_ps(c+i*stride,v[i]);
}
struct Buffer {
    struct Release { void operator()(float* p) const { _aligned_free(p); } };
    unique_ptr<float,Release> data;
    explicit Buffer(size_t size):data(static_cast<float*>(_aligned_malloc(size*sizeof(float),64))) {
        if(!data) throw bad_alloc();
        fill_n(ptr(),size,0.f);
    }
    float* ptr() { return data.get(); }
};
double seconds(Clock::time_point t) { return chrono::duration<double>(Clock::now()-t).count(); }

// Separate the short B-packing rendezvous from dispatch traffic.
struct alignas(64) Rendezvous {
    atomic<unsigned> arrivals=0,generation=0;
    char padding[56]{};
    void wait(unsigned count) {
        unsigned gen=generation.load();
        if(arrivals.fetch_add(1)==count-1) {
            arrivals.store(0);
            ++generation;
        } else while(generation.load()==gen) _mm_pause();
    }
};
struct Pool {
    Problem& x;
    Config cfg;
    bool fixed;
    int n,r,w,rows,ld,groups,cs,bk;
    vector<Mask> masks;
    vector<Lane> lanes;
    Buffer a,c;
    vector<Buffer> bs;
    barrier<> gate,packed;
    atomic<bool> stop=false,started=false,ok=true;
    atomic<unsigned> epoch=0,done=0;
    vector<jthread> workers;
    unique_ptr<Rendezvous> ready=make_unique<Rendezvous>();
    Pool(Problem& problem,Config config,const Topology& t,bool reuse):
        x(problem),cfg(config),fixed(reuse),n(cfg.workers),r(height[cfg.kernel]),w(width[cfg.kernel]),
        rows((x.m+r-1)/r),ld((x.n+w-1)/w*w),groups(cfg.local?max(1,int(t.l3.size())):1),
        cs(ld+(cfg.panel?16:0)),bk(x.k+(cfg.panel?1:0)),
        masks(t.order(cfg.spread)),lanes(n),a(rows*r*x.k),c(rows*r*cs),gate(n+1),packed(n) {
        masks.resize(n);
        copy_n(x.a.data(),x.m*x.k,a.ptr());
        fill_n(c.ptr(),rows*r*cs,NAN);
        for(int g=0;g<groups;g++) bs.emplace_back(bk*ld);
        if(fixed) pack(0,1);
        try {
            for(int i=0;i<n;i++) {
                lanes[i].first=rows*i/n;
                lanes[i].end=rows*(i+1)/n;
                lanes[i].group=t.group(masks[i]);
                workers.emplace_back([this,i]{worker(i);});
            }
        } catch(...) {stop=true; throw;}
        started=true;
    }
    ~Pool() {
        stop=true;
        if(cfg.spin) ++epoch;
        else gate.arrive_and_wait();
        workers.clear();
    }
    // The source leading dimension is rounded up to 16 and zero-filled.
    // Padding both strides breaks repeated cache-set collisions at powers of two.
    void pack16(int id,int count) {
        int from=x.k*id/count,to=x.k*(id+1)/count;
        for(auto& buf:bs) {
            float* dst=buf.ptr();
            for(int p0=from;p0<to;p0+=8) {
                int stopAt=min(p0+8,to);
                for(int j=0;j<ld;j+=16) for(int p=p0;p<stopAt;p++) {
                    auto src=&x.b[p*x.ld+j];
                    auto d=dst+j*bk+p*16;
                    _mm256_store_ps(d,_mm256_loadu_ps(src));
                    _mm256_store_ps(d+8,_mm256_loadu_ps(src+8));
                }
            }
        }
    }
    void pack(int id,int count) {
        if(cfg.panel) {pack16(id,count);return;}
        for(auto& buf:bs)
            for(int p0=x.k*id/count;p0<x.k*(id+1)/count;p0+=16)
                for(int j=0;j<ld;j+=w)
                    for(int p=p0;p<min(p0+16,x.k*(id+1)/count);p++) {
                        auto dest=buf.ptr()+j*x.k+p*w;
                        int valid=min(w,x.n-j);
                        copy_n(&x.b[p*x.ld+j],valid,dest);
                        fill(dest+valid,dest+w,0.f);
                    }
    }
    template<int R,int W>
    void block(int begin,int end,const float* b) {
        constexpr int maxTiles=132/R;
        alignas(64) float scratch[132*256];
        for(int row=begin;row<end;row+=maxTiles) {
            int limit=min(end-row,maxTiles);
            for(int p=0;p<x.k;p+=cfg.kc) {
                int depth=min(x.k-p,cfg.kc);
                for(int t=0;t<limit;t++) for(int q=0;q<depth;q++)
                    for(int i=0;i<R;i++)
                        scratch[(t*depth+q)*R+i]=a.ptr()[((row+t)*R+i)*x.k+p+q];
                for(int j=0;j<ld;j+=W) {
                    if(cfg.prefetch && j+cfg.prefetch*W<ld)
                        _mm_prefetch(reinterpret_cast<const char*>(b+(j+cfg.prefetch*W)*bk+p*W),_MM_HINT_T0);
                    if constexpr(R==6) if(cfg.panel && depth%4==0) {
                        zero_panel(scratch,b+j*bk+p*W,c.ptr()+row*R*cs+j,depth,cs,limit,p!=0);
                        continue;
                    }
                    for(int t=0;t<limit;t++) {
                        auto pa=scratch+t*depth*R;
                        auto pb=b+j*bk+p*W;
                        auto pc=c.ptr()+(row+t)*R*cs+j;
                        if constexpr(W==4) narrow(pa,pb,depth,pc,cs,p!=0);
                        else if constexpr(R==6) tile(pa,pb,depth,pc,cs,p!=0);
                        else micro<R,W>(pa,pb,depth,pc,cs,p!=0);
                    }
                }
            }
        }
    }
    void work(int i,int begin,int end) {
        const float* b=bs[cfg.local?lanes[i].group:0].ptr();
        switch(cfg.kernel) {
        case 0:block<6,16>(begin,end,b);break;
        case 1:block<4,16>(begin,end,b);break;
        case 2:block<4,24>(begin,end,b);break;
        case 3:block<8,8>(begin,end,b);break;
        case 4:block<12,8>(begin,end,b);break;
        case 5:block<16,4>(begin,end,b);break;
        }
    }
    void execute(int i) {
        auto& l=lanes[i];
        auto start=Clock::now();
        if(!fixed) pack(i,n);
        auto mid=Clock::now();
        if(!fixed) {
            if(cfg.panel && cfg.spin) ready->wait(unsigned(n));
            else packed.arrive_and_wait();
        }
        auto compute=Clock::now();
        if(!cfg.steal) work(i,l.first,l.end);
        else {
            int step=max(1,48/r);
            // Drain own queue, then same-L3 peers, then remote peers.
            for(int pass=0;pass<2;pass++) for(int offset=0;offset<n;offset++) {
                int j=(i+offset)%n;
                auto& q=lanes[j];
                if((l.group!=q.group)!=(pass==1)) continue;
                for(int at=q.next.fetch_add(step);at<q.end;at=q.next.fetch_add(step)) {
                    if(i!=j) ++l.stolen;
                    if(pass) ++l.remote;
                    work(i,at,min(at+step,q.end));
                }
            }
        }
        l.compute+=seconds(compute);
        l.pack+=chrono::duration<double>(mid-start).count();
        l.sync+=chrono::duration<double>(compute-mid).count();
    }
    void worker(int i) {
        if(!SetThreadAffinityMask(GetCurrentThread(),masks[i])) ok=false;
        while(!started) { if(stop) return; this_thread::yield(); }
        unsigned last=0;
        for(;;) {
            if(cfg.spin) {
                while(epoch.load()==last) _mm_pause();
                ++last;
            } else gate.arrive_and_wait();
            if(stop) return;
            execute(i);
            if(cfg.spin) ++done;
            else gate.arrive_and_wait();
        }
    }
    void run() {
        if(cfg.steal) for(auto& l:lanes) l.next=l.first;
        if(cfg.spin) {
            done=0; ++epoch;
            while(done.load()!=unsigned(n)) _mm_pause();
        } else {
            gate.arrive_and_wait();
            gate.arrive_and_wait();
        }
        if(!ok) throw runtime_error("Placement failed");
    }
    double check() {
        for(int i=0;i<x.m;i++) copy_n(c.ptr()+i*cs,x.n,x.c.data()+i*x.ld);
        return x.verify();
    }
};

struct Sample {
    double rate=0,time=0,error=0;
    int calls=0;
};
Sample batch(Pool& p,double duration) {
    Sample s;
    auto start=Clock::now();
    do {
        p.run();
        s.calls++;
        s.time=seconds(start);
    } while(s.time<duration);
    s.rate=2e-9*p.x.m*p.x.n*p.x.k*s.calls/s.time;
    s.error=p.check();
    return s;
}
void describe(Config c) {
    cout<<"{\"workers\":"<<c.workers<<",\"tile\":\""<<height[c.kernel]<<"x"<<width[c.kernel]
        <<"\",\"kc\":"<<c.kc<<",\"prefetch\":"<<c.prefetch<<",\"spread\":"<<c.spread
        <<",\"steal\":"<<c.steal<<",\"local_b\":"<<c.local<<",\"spin\":"<<c.spin<<",\"panel\":"<<c.panel<<"}";
}
double middle(vector<double> samples) {
    sort(samples.begin(),samples.end());
    return samples[samples.size()/2];
}
double score(Problem& x,Config c,const Topology& topo,bool fixed,double duration) {
    Pool p(x,c,topo,fixed);
    p.run();
    p.check();
    return batch(p,duration).rate;
}
struct Decision {
    Config choice;
    double baseline=0,challenger=0;
    bool fallback=false;
    double gain=0;
    int wins=0;
};
// Pair measurements in alternating order to reduce warm-up bias.
Decision confirm(Problem& x,const Topology& t,bool fixed,Config base,Config candidate,bool compare=false) {
    vector<double> a,b,ratios;
    int wins=0;
    double duration=compare?.30:.12;
    if(compare) cout<<",\"pairs_gflops\":[";
    for(int i=0;i<(compare?9:5);i++) {
        if(i%2==0) a.push_back(score(x,base,t,fixed,duration));
        b.push_back(score(x,candidate,t,fixed,duration));
        if(i%2) a.push_back(score(x,base,t,fixed,duration));
        ratios.push_back(b.back()/a.back());
        if(b.back()>a.back()) ++wins;
        if(compare) cout<<(i?",":"")<<"["<<a.back()<<","<<b.back()<<"]";
    }
    if(compare) cout<<"]";
    Decision d{candidate,middle(a),middle(b),false,100*(middle(ratios)-1),wins};
    if((d.gain<1.0 || d.challenger<d.baseline*1.01) && base!=candidate) {d.choice=base; d.fallback=true;}
    return d;
}
Config tune(Problem& x,const Topology& t,bool fixed,Config start,int cap,bool adaptive) {
    Config best=start;
    vector<Config> tried;
    double peak=0;
    cout<<",\"candidates\":[";
    auto test=[&](Config c) {
        if(find(tried.begin(),tried.end(),c)!=tried.end()) return;
        vector<double> rates;
        for(int i=0;i<3;i++) rates.push_back(score(x,c,t,fixed,.025));
        double g=middle(rates);
        if(!tried.empty()) cout<<",";
        tried.push_back(c);
        cout<<"{\"config\":";describe(c);cout<<",\"gflops\":"<<g<<"}";
        if(g>peak) {peak=g; best=c;}
    };
    test(start);
    if(adaptive) for(int n=1;n<=cap;n++) {
        Config c=start;
        c.workers=n;
        test(c);
        if(n>1 && n<int(t.cores.size())) {c.spread=true; test(c);}
    }
    Config phase=best;
    for(int k=0;k<6;k++) {auto c=phase;c.kernel=k;test(c);}
    phase=best;
    for(int kc:{64,128,192,256}) for(int pf:{0,1,3}) {
        auto c=phase;c.kc=kc;c.prefetch=pf; test(c);
    }
    phase=best;
    for(int bits=0;bits<16;bits++) {
        auto c=phase;
        c.spread=(bits&1)!=0; c.steal=(bits&2)!=0;
        c.local=(bits&4)!=0; c.spin=(bits&8)!=0;
        if(c.spin && c.workers>=int(t.threads.size())) continue;
        if(c.local && t.l3.size()<2) continue;
        test(c);
    }
    // Keep the original search intact and challenge it with the panel path.
    // Always include the physical-core count even if noisy SMT trials won.
    int winner=best.workers;
    for(int count:{start.workers,winner}) for(bool spin:{false,true}) {
        if(spin && count>=int(t.threads.size())) continue;
        Config fast{count};
        fast.panel=true;
        fast.spin=spin;
        fast.prefetch=1;
        test(fast);
        fast.prefetch=0;
        test(fast);
        fast.kc=192;
        fast.prefetch=1;
        test(fast);
    }
    cout<<"]";
    return best;
}

uint64_t ticks(FILETIME f) {return (uint64_t(f.dwHighDateTime)<<32)|f.dwLowDateTime;}
struct Cpu {
    uint64_t all=0,idle=0,proc=0;
    Cpu() {
        FILETIME i,k,u,a,b;
        if(GetSystemTimes(&i,&k,&u)) {all=ticks(k)+ticks(u);idle=ticks(i);}
        if(GetProcessTimes(GetCurrentProcess(),&a,&b,&k,&u)) proc=ticks(k)+ticks(u);
    }
};
void report(Problem& x,const Topology& t,bool fixed,Config c,bool stress) {
    Pool p(x,c,t,fixed);
    p.run();p.check();
    for(auto& l:p.lanes) {l.pack=l.compute=l.sync=0;l.stolen=l.remote=0;}
    Cpu before;
    double total=0,error=0,mean=0,var=0;
    int calls=0;
    vector<double> rates;
    cout<<",\"selected\":";describe(c);
    cout<<",\"samples_gflops\":[";
    do {
        Sample s=batch(p,stress?1.0:.2);
        if(calls) cout<<",";
        cout<<s.rate;
        error=max(error,s.error);
        total+=s.time;calls+=s.calls;
        rates.push_back(s.rate);
    } while(stress?total<60.:rates.size()<7);
    Cpu after;
    mean=accumulate(rates.begin(),rates.end(),0.)/double(rates.size());
    for(double g:rates) var+=(g-mean)*(g-mean);
    double cv=100*sqrt(var/double(rates.size()))/mean;
    double rate=2e-9*x.m*x.n*x.k*calls/total;
    cout<<"],\"gflops\":"<<rate<<",\"cv_pct\":"<<cv<<",\"median_gflops\":"<<middle(rates)
        <<",\"max_abs_error\":"<<setprecision(9)<<error<<",\"seconds\":"<<total
        <<",\"calls\":"<<calls<<setprecision(3);
    if(after.all>before.all && after.proc>=before.proc) {
        double all=double(after.all-before.all);
        double busy=100*(1-double(after.idle-before.idle)/all);
        double own=100*double(after.proc-before.proc)/all;
        cout<<",\"system_pct\":"<<busy<<",\"process_pct\":"<<own
            <<",\"other_pct_estimate\":"<<max(0.,busy-own)
            <<",\"possible_interference\":"<<(busy-own>10 || cv>5);
    }
    cout<<",\"lanes\":[";
    for(int i=0;i<p.n;i++) {
        auto& l=p.lanes[i];
        if(i) cout<<",";
        cout<<"{\"cpu\":"<<countr_zero(p.masks[i])<<",\"group\":"<<l.group
            <<",\"pack_ms\":"<<l.pack*1000<<",\"compute_ms\":"<<l.compute*1000
            <<",\"pack_sync_ms\":"<<l.sync*1000<<",\"dispatch_wait_ms\":"<<max(0.,total-l.pack-l.compute-l.sync)*1000
            <<",\"stolen\":"<<l.stolen<<",\"remote\":"<<l.remote<<"}";
    }
    cout<<"]";
}

double bandwidth() {
    constexpr int length=16*1024*1024;
    Buffer a(length),b(length);
    iota(a.ptr(),a.ptr()+length,0.f);
    auto start=Clock::now();
    for(int i=0;i<6;i++) {
        memcpy(b.ptr(),a.ptr(),length*sizeof(float));
        _ReadWriteBarrier();
        swap(a,b);
    }
    double took=seconds(start);
    if(a.ptr()[length-1]!=float(length-1)) throw runtime_error("Copy failed");
    return 6.*2*length*sizeof(float)/took/1e9;
}

void tests(const Topology& t) {
    bool half=zero::test_math();
    int count=min(4,int(t.cores.size()));
    int tested=0;
    for(auto shape:{array{1,1,1},array{13,31,193},array{137,65,401},array{256,48,129}}) {
        Problem x(shape[0],shape[1],shape[2]);
        for(int k=0;k<6;k++) for(int i=0;i<4;i++) {
            Config c{count,k,64*(i+1),i,i%2==0,i>=2,i==1 || i==2,i%2!=0};
            Pool p(x,c,t,i==1 || i==3);
            p.run();p.check();
            x.a[0]+=0.25f;
            p.a.ptr()[0]=x.a[0];
            for(int j=0;j<x.n;j++) x.ref[j]+=double(x.b[j])*0.25;
            p.run();p.check();
            ++tested;
        }
    }
    int panels=0;
    for(auto shape:{array{1,1,4},array{5,15,8},array{6,16,256},array{7,17,257},
                    array{136,35,260},array{265,49,513},array{273,96,384}}) {
        Problem x(shape[0],shape[1],shape[2]);
        for(int i=0;i<8;i++) {
            Config c{count,0,i%2?192:256,1};
            c.panel=true;
            c.spin=(i&2)!=0;
            c.steal=(i&4)!=0;
            bool reuse=(i&1)!=0;
            Pool p(x,c,t,reuse);
            p.run();p.check();
            // Change both the input and reference between calls to detect stale packing.
            if(!reuse) {
                x.b[0]=-x.b[0];
                for(int row=0;row<x.m;row++) x.ref[row*x.n]+=2.*x.a[row*x.k]*x.b[0];
            } else {
                p.a.ptr()[0]=x.a[0]=-x.a[0];
                for(int j=0;j<x.n;j++) x.ref[j]+=2.*x.a[0]*x.b[j];
            }
            p.run();p.check();
            ++panels;
        }
    }
    cout<<",\"panel_tests\":"<<panels;
    cout<<",\"scheduler_tests\":"<<tested<<",\"math_tests\":true,\"f16c\":"<<half;
}
}

void schedule_report(const vector<Mask>& cores,const vector<Mask>& logical,const vector<Mask>& l3,
                     const char* name,int argc,char** argv) {
    using namespace orchestrator;
    Topology t{cores,logical,l3};
    string mode=argv[1];
    if(mode=="--test") {tests(t);return;}
    string profile=argc>2?argv[2]:"adaptive";
    string packing=argc>3?argv[3]:"repack";
    string dim=argc>4?argv[4]:"1024";
    auto number=[](const string& arg) {
        if(arg.empty() || arg.size()>4 || arg.find_first_not_of("0123456789")!=string::npos)
            throw invalid_argument("Expected integer argument");
        return stoi(arg);
    };
    int size=number(dim);
    if(size<16 || size>2048) throw invalid_argument("Size must be 16..2048");
    if(packing!="fixed" && packing!="repack") throw invalid_argument("Use fixed or repack");
    bool fixed=packing=="fixed";
    int cap=min(16,int(logical.size())),physical=min(cap,int(cores.size()));
    bool adaptive=profile=="adaptive";
    int n=physical;
    if(profile=="gaming") n=min(physical,2);
    else if(profile=="balanced") n=min(physical,4);
    else if(profile=="performance") n=min(physical,6);
    else if(!adaptive && profile!="dedicated") n=number(profile);
    if(n<1 || n>cap) throw invalid_argument("Worker count outside allowed range");
    Config base{n},chosen=base;
    ostringstream key;
    key<<"031-2-"<<name<<profile<<packing<<size;
    for(auto m:cores) key<<"-c"<<m;
    for(auto m:l3) key<<"-l"<<m;
    for(auto m:logical) key<<"-t"<<m;
    uint64_t hash=14695981039346656037ull;
    for(unsigned char ch:key.str()) hash=(hash^ch)*1099511628211ull;
    string file="results/plan-"+to_string(hash)+".txt";
    Problem x(size,size,size);
    cout<<",\"scheduler\":{\"profile\":\""<<profile<<"\",\"size\":"<<size<<",\"fixed_b\":"<<fixed
        <<",\"copy_GBps\":"<<bandwidth();
    Config panel=base;
    panel.panel=true;
    panel.prefetch=1;
    panel.spin=n<int(logical.size());
    if(mode=="--compare") {
        auto result=confirm(x,t,fixed,base,panel,true);
        cout<<",\"baseline_gflops\":"<<result.baseline<<",\"panel_gflops\":"<<result.challenger
            <<",\"pair_gain_pct\":"<<result.gain<<",\"wins\":"<<result.wins<<",\"challenger\":";
        describe(panel);
        cout<<"}";
        return;
    }
    ifstream in(file);
    Config cached;
    bool hit=bool(in>>cached.workers>>cached.kernel>>cached.kc>>cached.prefetch>>cached.spread
                       >>cached.steal>>cached.local>>cached.spin>>cached.panel)
        && (!cached.panel || cached.kernel==0)
        && cached.workers>=1 && cached.workers<=cap && (adaptive || cached.workers==n)
        && cached.kernel>=0 && cached.kernel<6 && cached.kc>=64 && cached.kc<=256 && cached.kc%64==0
        && cached.prefetch>=0 && cached.prefetch<=3 && (!cached.spin || cached.workers<int(logical.size()));
    in.close();
    bool search=mode=="--tune" || !hit;
    cout<<",\"cache_hit\":"<<(!search);
    if(search) {
        cerr<<"Tuning "<<profile<<" "<<packing<<" "<<size<<"\n";
        chosen=tune(x,t,fixed,base,cap,adaptive);
    } else chosen=cached;
    // Shortlist the physical-core panel independently of noisy screening rounds.
    if(search && chosen!=panel && chosen!=base && size>=128) {
        auto runoff=confirm(x,t,fixed,chosen,panel);
        chosen=runoff.choice;
        cout<<",\"panel_runoff_gain_pct\":"<<runoff.gain;
    }
    if(search && chosen==base && size>=128) chosen=panel;
    auto result=confirm(x,t,fixed,base,chosen);
    if(search && size>=128 && result.fallback && chosen!=panel) {
        chosen=panel;
        result=confirm(x,t,fixed,base,chosen);
    }
    cout<<",\"challenger\":";describe(chosen);
    cout<<",\"pair_gain_pct\":"<<result.gain<<",\"wins\":"<<result.wins;
    cout<<",\"baseline_gflops\":"<<result.baseline<<",\"candidate_gflops\":"<<result.challenger
        <<",\"fallback\":"<<result.fallback;
    if(search || result.fallback) {
        chosen=result.choice;
        CreateDirectoryA("results",nullptr);
        ofstream out(file);
        out<<chosen.workers<<" "<<chosen.kernel<<" "<<chosen.kc<<" "<<chosen.prefetch<<" "
           <<chosen.spread<<" "<<chosen.steal<<" "<<chosen.local<<" "<<chosen.spin<<" "<<chosen.panel<<"\n";
        out.close();
        if(!out) throw runtime_error("Could not save plan in results");
    }
    cerr<<"Measuring "<<result.choice.workers<<" workers\n";
    report(x,t,fixed,result.choice,mode=="--stress");
    cout<<"}";
}
