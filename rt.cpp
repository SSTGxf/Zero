#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#undef near
#include "rt_scene.h"
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <thread>

namespace rt {
using Clock=std::chrono::steady_clock;
using Mask=DWORD_PTR;
double elapsed(Clock::time_point start) {
    return std::chrono::duration<double>(Clock::now()-start).count();
}
std::vector<Mask> placement(bool smt=false) {
    Mask allowed=0,system=0;
    if(GetActiveProcessorGroupCount()!=1 || !GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system))
        throw std::runtime_error("Requires one processor group");
    DWORD bytes=0;
    GetLogicalProcessorInformation(nullptr,&bytes);
    std::vector<SYSTEM_LOGICAL_PROCESSOR_INFORMATION> entries(bytes/sizeof(SYSTEM_LOGICAL_PROCESSOR_INFORMATION));
    if(!GetLogicalProcessorInformation(entries.data(),&bytes)) throw std::runtime_error("CPU query failed");
    std::vector<Mask> out;
    for(auto& entry:entries) if(entry.Relationship==RelationProcessorCore) {
        Mask m=entry.ProcessorMask&allowed;
        if(m) out.push_back(m&(~m+1));
    }
    if(out.empty()) throw std::runtime_error("No available cores");
    std::sort(out.begin(),out.end());
    if(smt) {
        for(auto m:out) allowed&=~m;
        while(allowed) {out.push_back(allowed&(~allowed+1));allowed&=allowed-1;}
    }
    return out;
}
Hit reference(const World& w,Ray r,float limit) {
    Hit h{limit,-1};
    for(int i=0;i<int(w.tris.size());i++) {
        auto& t=w.tris[i];
        V p=cross(r.d,t.f),s=r.o-t.a,q=cross(s,t.e);
        double det=dot(t.e,p);
        if(fabs(det)<1.e-9) continue;
        double u=dot(p,s)/det,v=dot(q,r.d)/det;
        if(u<-.000001 || v<-.000001 || u+v>1.000001) continue;
        double at=dot(q,t.f)/det;
        if(at>eps && at<h.t) h={float(at),i};
    }
    return h;
}
void validate(const World& w) {
    auto require=[](bool good){if(!good) throw std::runtime_error("Geometry check failed");};
    World basic;
    basic.triangle({-1,-1,2},{1,-1,2},{0,1,2},0);
    basic.triangle({-1,-1,4},{1,-1,4},{0,1,4},1);
    basic.build(0,2);
    Ray straight{{0,0,0},{0,0,1}};
    require(basic.trace(straight).t==2);
    require(basic.trace<true>(straight,1.99f).id<0);
    require(basic.trace<true>(straight,2.01f).id>=0);
    require(basic.trace({{0,0,3},{0,0,-1}}).t==1);
    require(basic.trace({{0,0,0},{1,0,0}}).id<0);
    require(basic.trace({{0,0,2},{0,0,1}}).t==2);
    require(basic.trace({{4,0,0},{0,0,1}}).id<0);
    unsigned seed=3800;
    Camera cam({},640,360);
    int hits=0;
    for(int i=0;i<4096;i++) {
        Ray r=i%2?cam.ray(rnd(seed)*640,rnd(seed)*360):
            Ray{{rnd(seed)*8-4,rnd(seed)*5,rnd(seed)*14-5},unit({rnd(seed)-.5f,rnd(seed)-.5f,rnd(seed)-.5f})};
        Hit a=reference(w,r,farClip),b=w.trace(r);
        float limit=.02f+12*rnd(seed);
        if((a.id<0)!=(b.id<0) || fabsf(a.t-b.t)>.0002f*max(1.f,a.t) ||
            (a.t<limit)!=(w.trace<true>(r,limit).id>=0))
            throw std::runtime_error("Scalar mismatch on ray "+std::to_string(i));
        hits+=a.id>=0;
    }
    require(hits>1000 && hits<4096);
}
enum class Pass { primary, shadow, image };
struct Frame {
    int w,h;
    std::vector<unsigned> data;
    explicit Frame(int width,int height):w(width),h(height),data(w*h){}
    uint64_t hash() const {
        uint64_t v=14695981039346656037ull;
        for(auto x:data) v=(v^x)*1099511628211ull;
        return v;
    }
    BITMAPINFO info() const {
        BITMAPINFO b{};
        auto& h1=b.bmiHeader;
        h1.biSize=sizeof(h1);h1.biWidth=w;h1.biHeight=-h;
        h1.biPlanes=1;h1.biBitCount=32;h1.biCompression=BI_RGB;
        return b;
    }
    void save(const char* path) const {
        auto header=info().bmiHeader;
        BITMAPFILEHEADER file{};
        file.bfType=0x4d42;
        file.bfOffBits=sizeof(file)+sizeof(header);
        file.bfSize=file.bfOffBits+DWORD(data.size()*4);
        std::ofstream out(path,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&file),sizeof(file));
        out.write(reinterpret_cast<const char*>(&header),sizeof(header));
        out.write(reinterpret_cast<const char*>(data.data()),data.size()*4);
        out.close();
        if(!out) throw std::runtime_error("BMP write failed");
    }
};
struct Renderer {
    const World& world;
    Frame& frame;
    Camera cam;
    int grid=1;
    Pass mode=Pass::image;
    std::vector<Counts> stats;
    std::atomic<int> next{0};
    std::barrier<> gate;
    std::atomic<bool> started=false,stop=false,ok=true;
    std::vector<std::jthread> pool;
    Renderer(const World& w,Frame& f,const std::vector<Mask>& cores,int n):
        world(w),frame(f),cam({},f.w,f.h),stats(n),gate(n+1) {
        try {
            for(int i=0;i<n;i++) pool.emplace_back([&,i] {
                if(!SetThreadAffinityMask(GetCurrentThread(),cores[i])) ok=false;
                while(!started) {if(stop) return;std::this_thread::yield();}
                while(true) {
                    gate.arrive_and_wait();
                    if(stop) return;
                    worker(i);
                    gate.arrive_and_wait();
                }
            });
        } catch(...) {stop=true;throw;}
        started=true;
    }
    ~Renderer() {stop=true;gate.arrive_and_wait();pool.clear();}
    void worker(int id) {
        Counts counts;
        const int across=(frame.w+31)/32,tiles=across*((frame.h+7)/8);
        for(int t=next.fetch_add(1);t<tiles;t=next.fetch_add(1)) {
            int x0=(t%across)*32,y0=(t/across)*8;
            for(int y=y0;y<min(frame.h,y0+8);y++) for(int x=x0;x<min(frame.w,x0+32);x++) {
                int index=y*frame.w+x;
                if(mode==Pass::primary) {
                    ++counts.primary;
                    auto hit=world.trace(cam.ray(x+.5f,y+.5f));
                    frame.data[index]=std::bit_cast<unsigned>(hit.t);
                } else if(mode==Pass::shadow) {
                    // Direct visibility probe from a fixed grid over the courtyard.
                    ++counts.shadow;
                    V p{(x+.5f)*7.f/frame.w-3.5f,.17f,(y+.5f)*12.f/frame.h-5};
                    frame.data[index]=world.trace<true>({p,cam.sun}).id>=0?1:0;
                } else {
                    V color{};
                    unsigned seed=hash32(unsigned(index)+3800);
                    for(int i=0;i<grid;i++) for(int j=0;j<grid;j++) {
                        ++counts.primary;
                        color=color+shade(world,cam,cam.ray(x+(i+.5f)/grid,y+(j+.5f)/grid),counts,seed);
                    }
                    frame.data[index]=pixel(color*(1.f/(grid*grid)));
                }
            }
        }
        stats[id]=counts;
    }
    Counts render(View v,Pass pass=Pass::image,int samples=1) {
        mode=pass;cam=Camera(v,frame.w,frame.h);grid=samples;next=0;
        gate.arrive_and_wait();gate.arrive_and_wait();
        if(!ok) throw std::runtime_error("CPU affinity failed");
        Counts total;
        for(auto s:stats) total.add(s);
        return total;
    }
};

void bench(const World& w,const std::vector<Mask>& cores,bool hd) {
    Frame f(hd?1280:640,hd?720:360);
    uint64_t hashes[3]{};
    bool comma=false;
    std::cout<<std::fixed<<std::setprecision(3)<<"{\"width\":"<<f.w<<",\"height\":"<<f.h<<",\"triangles\":"<<w.tris.size()<<",\"runs\":[";
    int available=int(cores.size()),physical=int(placement().size());
    for(int n=1;n<=available;n++) {
        if(n!=1 && n!=4 && n!=6 && n!=physical && n!=available) continue;
        Renderer r(w,f,cores,n);
        for(auto pass:{Pass::primary,Pass::shadow,Pass::image}) {
            const char* label=pass==Pass::primary?"primary":pass==Pass::shadow?"shadow":"shaded";
            std::cerr<<label<<" / "<<n<<" workers\n";
            Counts c=r.render({},pass);
            if(n==1) hashes[int(pass)]=f.hash();
            if(f.hash()!=hashes[int(pass)]) throw std::runtime_error("Worker output mismatch");
            std::vector<double> ms;
            auto start=Clock::now();
            do {
                auto a=Clock::now();
                auto check=r.render({},pass);
                ms.push_back(elapsed(a)*1000);
                if(check.total()!=c.total()) throw std::runtime_error("Ray count mismatch");
            } while(elapsed(start)<1.0 || ms.size()<5);
            double seconds=elapsed(start);
            if(f.hash()!=hashes[int(pass)]) throw std::runtime_error("Unstable output");
            std::sort(ms.begin(),ms.end());
            double fps=double(ms.size())/seconds;
            if(comma) std::cout<<",";
            comma=true;
            std::cout<<"{\"workers\":"<<n<<",\"pass\":\""<<label<<"\",\"frames\":"<<ms.size()
                     <<",\"seconds\":"<<seconds<<",\"primary\":"<<c.primary<<",\"shadow\":"<<c.shadow
                     <<",\"reflections\":"<<c.bounce<<",\"mrays_s\":"<<fps*double(c.total())/1e6
                     <<",\"frames_s\":"<<fps<<",\"p50_ms\":"<<ms[ms.size()/2]
                     <<",\"p95_ms\":"<<ms[(ms.size()*95-1)/100]<<"}";
        }
    }
    std::cout<<"]}\n";
}

LRESULT CALLBACK windowProc(HWND hwnd,UINT msg,WPARAM key,LPARAM param) {
    if(msg==WM_CLOSE || (msg==WM_KEYDOWN && key==VK_ESCAPE)) {DestroyWindow(hwnd);return 0;}
    if(msg==WM_DESTROY) {PostQuitMessage(0);return 0;}
    return DefWindowProcW(hwnd,msg,key,param);
}
void viewer(const World& world,const std::vector<Mask>& cores,bool smoke,bool hd) {
    Frame frame(hd?1280:640,hd?720:360);
    Renderer renderer(world,frame,cores,int(cores.size()));
    WNDCLASSW wc{};
    wc.lpfnWndProc=windowProc;wc.hInstance=GetModuleHandleW(nullptr);
    wc.lpszClassName=L"ZeroCourtyard";wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));
    if(!RegisterClassW(&wc)) throw std::runtime_error("Window class unavailable");
    HWND wnd=CreateWindowW(wc.lpszClassName,L"ZERO RT   /   Courtyard",WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT,CW_USEDEFAULT,1120,680,nullptr,nullptr,wc.hInstance,nullptr);
    if(!wnd) throw std::runtime_error("Window unavailable");
    if(!smoke) ShowWindow(wnd,SW_SHOW);
    View view;
    auto last=Clock::now(),update=last;
    int frames=0;
    auto info=frame.info();
    while(true) {
        MSG msg{};
        while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            if(msg.message==WM_QUIT) return;
            if(msg.message==WM_KEYDOWN && !(msg.lParam&(1<<30))) {
                if(msg.wParam=='R') view.reflections=!view.reflections;
                if(msg.wParam=='O') view.ao=!view.ao;
                if(msg.wParam=='H') view.shadows=!view.shadows;
                if(msg.wParam==VK_SPACE) view=View{};
            }
            TranslateMessage(&msg);DispatchMessageW(&msg);
        }
        if(IsIconic(wnd)) {WaitMessage();continue;}
        float dt=min(.1f,float(elapsed(last)));last=Clock::now();
        auto held=[&](int key){return GetForegroundWindow()==wnd && (GetAsyncKeyState(key)&0x8000)!=0;};
        view.yaw=std::clamp(view.yaw+dt*.45f*(held('D')-held('A')),-.40f,.40f);
        view.pitch=std::clamp(view.pitch+dt*.45f*(held(VK_UP)-held(VK_DOWN)),-.13f,.50f);
        view.distance=std::clamp(view.distance+dt*3*(held('S')-held('W')),2.5f,8.f);
        view.light+=dt*(held('E')-held('Q'));
        renderer.render(view);
        RECT rect{};GetClientRect(wnd,&rect);
        HDC dc=GetDC(wnd);
        int width=min(int(rect.right),int(rect.bottom*16/9)),height=width*9/16;
        int left=(rect.right-width)/2,top=(rect.bottom-height)/2;
        PatBlt(dc,0,0,rect.right,top,BLACKNESS);
        PatBlt(dc,0,top+height,rect.right,rect.bottom-top-height,BLACKNESS);
        PatBlt(dc,0,top,left,height,BLACKNESS);
        PatBlt(dc,left+width,top,rect.right-left-width,height,BLACKNESS);
        int lines=StretchDIBits(dc,left,top,width,height,0,0,frame.w,frame.h,frame.data.data(),&info,DIB_RGB_COLORS,SRCCOPY);
        ReleaseDC(wnd,dc);
        if(smoke) {
            DestroyWindow(wnd);
            if(lines==0 || lines==-1) throw std::runtime_error("GDI blit unavailable");
            std::cout<<"Viewer smoke passed\n";return;
        }
        frames++;
        if(elapsed(update)>.5) {
            wchar_t title[256];
            swprintf_s(title,L"ZERO RT   /   COURTYARD     %.1f FPS     %zu workers     WASD orbit/zoom    Up/Down tilt    Q/E sun    R reflection %d    H shadow %d    O AO %d",
                frames/elapsed(update),cores.size(),int(view.reflections),int(view.shadows),int(view.ao));
            SetWindowTextW(wnd,title);update=Clock::now();frames=0;
        }
    }
}
}

#include "rt_scale.h"
#ifdef ZERO_GPU
#include "rt_gpu.h"
#endif

int rt_run(int argc,char** argv) {
    using namespace rt;
    std::string mode=argc>1?argv[1]:"--view";
#ifdef ZERO_GPU
    if(argc==2 && (mode=="--gpu" || mode=="--gpu-check")) return gpu_test(mode=="--gpu-check",false);
    if(argc==2 && mode=="--fermi-pairs") return gpu_test(false,true,false,true);
    if(argc==2 && (mode=="--fermi-fast" || mode=="--fermi-fast-check")) return gpu_test(mode=="--fermi-fast-check",true,true);
    if(argc==2 && (mode=="--fermi" || mode=="--fermi-check")) return gpu_test(mode=="--fermi-check",true);
#endif
    if(argc>2 || (mode!="--million" && mode!="--hd-smt" && mode!="--hd" && mode!="--bench-hd" && mode!="--view" && mode!="--test" && mode!="--bench" && mode!="--render" && mode!="--smoke")) {
        std::cerr<<"zero-rt.exe [--test|--million|--bench|--bench-hd|--render|--view|--hd|--hd-smt|--smoke]\n";return 2;
    }
    World w;
    courtyard(w);
    if(mode=="--million") {scale_test(w);return 0;}
    auto cores=placement(mode=="--bench" || mode=="--bench-hd" || mode=="--hd-smt");
    if(mode=="--test") {
        validate(w);
        Frame frame(193,109);
        View view;
        view.ao=true;
        uint64_t signature;
        {
            Renderer r(w,frame,cores,1);
            auto c=r.render(view);
            signature=frame.hash();
            if(!c.shadow || !c.ao || !c.bounce || c.primary!=193*109) throw std::runtime_error("Missing rays");
        }
        Renderer r(w,frame,cores,int(cores.size()));
        std::fill(frame.data.begin(),frame.data.end(),0);
        r.render(view);
        if(signature!=frame.hash()) throw std::runtime_error("Different frame hash");
        view.shadows=false;view.reflections=false;view.ao=false;
        auto off=r.render(view);
        if(signature==frame.hash() || off.total()!=off.primary) throw std::runtime_error("Toggle failure");
        std::cout<<"{\"rays_checked\":4096,\"triangles\":"<<w.tris.size()<<",\"nodes\":"<<w.nodes.size()<<",\"wide_nodes\":"<<w.wide.size()
                 <<",\"physical_workers\":"<<cores.size()<<",\"logical_workers\":"<<placement(true).size()<<",\"deterministic\":true}\n";
    } else if(mode=="--render") {
        Frame frame(1280,720);
        Renderer r(w,frame,cores,int(cores.size()));
        View v;v.ao=true;
        auto c=r.render(v,Pass::image,4);
        CreateDirectoryW(L"results",nullptr);
        frame.save("results/courtyard.bmp");
        std::cout<<"results/courtyard.bmp   "<<c.total()<<" rays\n";
    } else if(mode=="--bench" || mode=="--bench-hd") bench(w,cores,mode=="--bench-hd");
    else viewer(w,cores,mode=="--smoke",mode=="--hd" || mode=="--hd-smt");
    return 0;
}
