#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include "build/rt_shader.h"
#include "build/fermi_shader.h"
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"dxgi.lib")

namespace rt {
using Microsoft::WRL::ComPtr;
inline void dx(HRESULT h,const char* task) {
    if(FAILED(h)) {
        char err[160];
        sprintf_s(err,"%s failed: HRESULT 0x%08X",task,unsigned(h));
        throw std::runtime_error(err);
    }
}
struct GpuNode {V lo;unsigned skip;V hi;unsigned leaf;};
struct GpuFace {V a;unsigned material;V e;float pad;V f;float pad2;V n;float pad3;};
struct Params {V eye;unsigned width;V forward;unsigned height;V right;float scale;V up;unsigned mode;V sun;unsigned end;};
static_assert(sizeof(GpuNode)==32 && sizeof(GpuFace)==64 && sizeof(Params)==80);

struct DirectCompute {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11ComputeShader> shader;
    ComPtr<ID3D11Buffer> constants,output,staging;
    ComPtr<ID3D11UnorderedAccessView> uav;
    ComPtr<ID3D11ShaderResourceView> hierarchy,geometry;
    ComPtr<ID3D11Query> event;
    unsigned groupY=8;
    ComPtr<ID3D11ComputeShader> grouped;
    unsigned nodeCount=0,w=0,h=0;
    DXGI_ADAPTER_DESC1 desc{};
    explicit DirectCompute(bool fermi) {
        ComPtr<IDXGIFactory1> factory;
        dx(CreateDXGIFactory1(IID_PPV_ARGS(&factory)),"DXGI");
        for(UINT i=0;;i++) {
            ComPtr<IDXGIAdapter1> adapter;
            auto hr=factory->EnumAdapters1(i,&adapter);
            if(hr==DXGI_ERROR_NOT_FOUND) break;
            dx(hr,"Enumerate");
            dx(adapter->GetDesc1(&desc),"Adapter description");
            if(desc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            if(fermi) {
                if(desc.VendorId!=0x10de || desc.DeviceId!=0x1081 || !wcsstr(desc.Description,L"GTX 570")) continue;
            } else if(desc.VendorId!=0x1002 || !wcsstr(desc.Description,L"5700 XT")) continue;
            D3D_FEATURE_LEVEL level=D3D_FEATURE_LEVEL_11_0;
            dx(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,0,&level,1,
                D3D11_SDK_VERSION,&device,nullptr,&ctx),"Create D3D11 device");
            break;
        }
        if(!device) throw std::runtime_error(fermi?"Hardware GTX 570 unavailable":"Hardware RX 5700 XT unavailable");
        dx(device->CreateComputeShader(zero_shader,sizeof(zero_shader),nullptr,&shader),"Compute shader");
        if(fermi) dx(device->CreateComputeShader(fermi_shader,sizeof(fermi_shader),nullptr,&grouped),"Fermi shader");
        ctx->CSSetShader(shader.Get(),nullptr,0);
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        dx(device->CreateQuery(&q,&event),"Fence");
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(Params);b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        dx(device->CreateBuffer(&b,nullptr,&constants),"Camera");
        ctx->CSSetConstantBuffers(0,1,constants.GetAddressOf());
    }
    void finish() {
        ctx->End(event.Get());
        ctx->Flush();
        auto t=Clock::now();
        for(;;) {
            HRESULT hr=ctx->GetData(event.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_OK) return;
            dx(hr,"GPU completion");
            if(elapsed(t)>15) throw std::runtime_error("GPU timeout");
            std::this_thread::yield();
        }
    }
    template<class T>
    void upload(const std::vector<T>& src,ComPtr<ID3D11ShaderResourceView>& view) {
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=UINT(sizeof(T)*src.size());b.StructureByteStride=sizeof(T);
        b.Usage=D3D11_USAGE_IMMUTABLE;b.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        D3D11_SUBRESOURCE_DATA data{src.data(),0,0};
        ComPtr<ID3D11Buffer> buffer;
        dx(device->CreateBuffer(&b,&data,&buffer),"Scene buffer");
        D3D11_SHADER_RESOURCE_VIEW_DESC v{};
        v.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;v.Buffer.NumElements=UINT(src.size());
        dx(device->CreateShaderResourceView(buffer.Get(),&v,view.ReleaseAndGetAddressOf()),"Scene view");
    }
    void scene(const World& world) {
        nodeCount=unsigned(world.nodes.size());
        std::vector<GpuFace> faces;
        faces.reserve(world.tris.size());
        for(auto& t:world.tris) faces.push_back({t.a,unsigned(t.material),t.e,0,t.f,0,t.n,0});
        std::vector<GpuNode> nodes(nodeCount);
        // The CPU builder emits preorder nodes and contiguous leaf ranges.
        // Compute the index just beyond each subtree for stackless traversal.
        unsigned end=unsigned(faces.size());
        for(int i=int(nodeCount)-1;i>=0;i--) {
            auto& n=world.nodes[i];
            unsigned skip=unsigned(i+1),leaf=0;
            if(n.packet>=0) {
                unsigned length=end-unsigned(n.first);
                if(!length || length>8) throw std::runtime_error("Invalid leaf");
                end=unsigned(n.first);leaf=(end<<4)|length;
            } else {
                if(n.left!=i+1 || nodes[n.left].skip!=unsigned(n.right)) throw std::runtime_error("Non-preorder BVH");
                skip=nodes[n.right].skip;
            }
            nodes[i]={n.box.lo,skip,n.box.hi,leaf};
        }
        if(end || nodes.front().skip!=nodeCount) throw std::runtime_error("Invalid root");
        upload(nodes,hierarchy);upload(faces,geometry);
        ctx->CSSetShaderResources(0,1,hierarchy.GetAddressOf());
        ctx->CSSetShaderResources(1,1,geometry.GetAddressOf());
        finish();
    }
    void setup(const Frame& f,Pass pass) {
        w=unsigned(f.w);h=unsigned(f.h);
        Camera cam({},f.w,f.h);
        Params p{cam.eye,w,cam.forward,h,cam.right,cam.scale,cam.up,unsigned(pass),cam.sun,nodeCount};
        ctx->UpdateSubresource(constants.Get(),0,nullptr,&p,0,0);
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=w*h*4;b.StructureByteStride=4;b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        b.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
        dx(device->CreateBuffer(&b,nullptr,output.ReleaseAndGetAddressOf()),"Output");
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;u.Buffer.NumElements=w*h;
        dx(device->CreateUnorderedAccessView(output.Get(),&u,uav.ReleaseAndGetAddressOf()),"Output view");
        ctx->CSSetUnorderedAccessViews(0,1,uav.GetAddressOf(),nullptr);
        b.BindFlags=b.MiscFlags=b.StructureByteStride=0;
        b.Usage=D3D11_USAGE_STAGING;b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        dx(device->CreateBuffer(&b,nullptr,staging.ReleaseAndGetAddressOf()),"Readback");
    }
    void select(bool fast) {
        if(fast && !grouped) throw std::runtime_error("Fermi shader unavailable");
        groupY=fast?16:8;
        ctx->CSSetShader(fast?grouped.Get():shader.Get(),nullptr,0);
    }
    void render() {ctx->Dispatch((w+7)/8,(h+groupY-1)/groupY,1);finish();}
    void read(Frame& f) {
        ctx->CopyResource(staging.Get(),output.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        dx(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map),"Map pixels");
        memcpy(f.data.data(),map.pData,f.data.size()*4);
        ctx->Unmap(staging.Get(),0);
    }
};

struct Comparison {uint64_t rays=0;unsigned bad=0;double mae=0;};
Comparison compare(const Frame& cpu,Frame& gpu,Pass pass,Counts c) {
    Comparison v;
    for(size_t i=0;i<cpu.data.size();i++) {
        unsigned a=cpu.data[i],b=gpu.data[i];
        if(pass==Pass::primary) {
            float x=std::bit_cast<float>(a),y=std::bit_cast<float>(b);
            v.bad+=!std::isfinite(y) || fabsf(x-y)>.0005f*max(1.f,x);
            v.rays++;
        } else if(pass==Pass::shadow) {
            v.bad+=a!=b;v.rays++;
        } else {
            unsigned count=b>>24;
            if(!count || count>4) throw std::runtime_error("Invalid shader ray count");
            v.rays+=count;
            int peak=0;
            for(int shift:{0,8,16}) {
                int delta=abs(int((a>>shift)&255)-int((b>>shift)&255));
                v.mae+=delta;peak=max(peak,delta);
            }
            v.bad+=peak>3;
            gpu.data[i]&=0xffffff;
        }
    }
    v.mae/=3.*double(cpu.data.size());
    std::cerr<<"  outliers="<<v.bad<<" MAE="<<v.mae<<" rays CPU/GPU="<<c.total()<<"/"<<v.rays<<"\n";
    if(v.bad*1000ull>cpu.data.size() || v.mae>.15 ||
        fabs(double(v.rays)-double(c.total()))>.001*double(c.total()))
        throw std::runtime_error("CPU/GPU parity check failed");
    return v;
}
template<class F>
void timed(F run,uint64_t rays) {
    std::vector<double> times;
    auto start=Clock::now();
    do {
        auto t=Clock::now();
        run();
        times.push_back(elapsed(t)*1000);
    } while(elapsed(start)<1.25 || times.size()<10);
    double seconds=elapsed(start),fps=double(times.size())/seconds;
    std::sort(times.begin(),times.end());
    std::cout<<"{\"frames\":"<<times.size()<<",\"seconds\":"<<seconds<<",\"fps\":"<<fps
        <<",\"p95_ms\":"<<times[(95*times.size()-1)/100]<<",\"mrays_s\":"<<fps*double(rays)/1e6<<"}";
}
// Both shaders use the same scene buffers, camera, output and completion fence.
void fermi_pairs(DirectCompute& gpu,Frame& output,uint64_t expected) {
    std::cout<<",\"pairs\":[";
    for(int round=0;round<5;round++) {
        std::cout<<(round?",{":"{");
        for(int j=0;j<2;j++) {
            bool fast=(round+j)%2!=0;
            gpu.select(fast);
            gpu.render();
            auto start=Clock::now();
            int frames=0;
            do {gpu.render();frames++;} while(elapsed(start)<.5 || frames<10);
            double sec=elapsed(start);
            gpu.read(output);
            if(output.hash()!=expected) throw std::runtime_error("Fermi shader output changed");
            if(j) std::cout<<",";
            std::cout<<(fast?"\"grouped\":":"\"original\":")<<frames/sec;
        }
        std::cout<<"}";
    }
    std::cout<<"]";
    gpu.select(false);
}
int gpu_test(bool checkOnly,bool fermi,bool optimized=false,bool pairs=false) {
    DirectCompute gpu(fermi);
    gpu.select(optimized);
    const char* model=fermi?"NVIDIA GeForce GTX 570":"AMD Radeon RX 5700 XT";
    std::cerr<<model<<" / PCI "<<std::hex<<gpu.desc.VendorId<<":"<<gpu.desc.DeviceId<<std::dec<<"\n";
    World base,dense;
    courtyard(base);
    double generation=0,build=0;
    make_dense(base,dense,generation,build);
    auto cores=placement(true);
    std::cout<<std::fixed<<std::setprecision(6)<<"{\"gpu\":\""<<model<<"\",\"device_id\":"<<gpu.desc.DeviceId
        <<",\"optimized\":"<<(optimized?"true":"false")<<",\"vram_bytes\":"<<gpu.desc.DedicatedVideoMemory<<",\"cpu_workers\":"<<cores.size()
        <<",\"dense_build_s\":"<<build<<",\"runs\":[";
    bool comma=false;
    CreateDirectoryW(L"results",nullptr);
    for(auto world:{&base,&dense}) {
        auto t=Clock::now();
        gpu.scene(*world);
        auto upload=elapsed(t);
        for(int width:{640,1280}) {
            Frame referenceFrame(width,width*9/16),gpuFrame(width,width*9/16);
            Renderer cpu(*world,referenceFrame,cores,int(cores.size()));
            for(auto pass:{Pass::primary,Pass::shadow,Pass::image}) {
                const char* name=pass==Pass::image?"shaded":pass==Pass::primary?"primary":"shadow";
                std::cerr<<world->tris.size()<<" / "<<width<<" / "<<name<<"\n";
                Counts c=cpu.render({},pass);
                gpu.setup(gpuFrame,pass);
                gpu.render();gpu.read(gpuFrame);
                uint64_t rawHash=gpuFrame.hash();
                auto match=compare(referenceFrame,gpuFrame,pass,c);
                if(pass==Pass::image && width==1280 && world==&dense) {
                    gpuFrame.save(fermi?"results/gtx570-million.bmp":"results/5700xt-million.bmp");
                    referenceFrame.save("results/3800x-million.bmp");
                }
                if(comma) std::cout<<",";
                comma=true;
                std::cout<<"{\"triangles\":"<<world->tris.size()<<",\"scene_upload_s\":"<<upload
                    <<",\"width\":"<<width<<",\"pass\":\""<<name<<"\",\"outliers\":"<<match.bad
                    <<",\"mae\":"<<match.mae<<",\"cpu_rays\":"<<c.total()<<",\"gpu_rays\":"<<match.rays;
                if(pairs) fermi_pairs(gpu,gpuFrame,rawHash);
                else if(!checkOnly) {
                    std::cout<<",\"trials\":[";
                    auto cpuHash=referenceFrame.hash();
                    auto gpuHash=gpuFrame.hash();
                    for(int round=0;round<3;round++) {
                        if(round) std::cout<<",";
                        std::cout<<"{";
                        for(int j=0;j<2;j++) {
                            if(j) std::cout<<",";
                            if((round+j)%2) {
                                std::cout<<"\"gpu\":";
                                timed([&]{gpu.render();},match.rays);
                                gpu.read(gpuFrame);
                                if(pass==Pass::image) for(auto& pixel:gpuFrame.data) pixel&=0xffffff;
                                if(gpuFrame.hash()!=gpuHash) throw std::runtime_error("Unstable GPU result");
                            } else {
                                std::cout<<"\"cpu\":";
                                timed([&]{cpu.render({},pass);},c.total());
                                if(referenceFrame.hash()!=cpuHash) throw std::runtime_error("Unstable CPU result");
                            }
                        }
                        std::cout<<"}";
                    }
                    std::cout<<"]";
                }
                std::cout<<"}"<<std::flush;
            }
        }
    }
    std::cout<<"]}\n";
    return 0;
}
}
