#include "gpu_query.h"
#include <iostream>
using namespace zero::geometry;
int main(int argc,char** argv) try {
    ComPtr<ID3D11Device> device;ComPtr<ID3D11DeviceContext> ctx;
    require(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx));
    V vertices[]={{-1,-1,2},{1,-1,2},{0,1,2}};
    uint16_t indices[]={0,1,2};
    auto make=[&](const void* p,UINT n,UINT flags){
        D3D11_BUFFER_DESC d{};d.ByteWidth=n;d.BindFlags=flags;d.Usage=D3D11_USAGE_DEFAULT;
        D3D11_SUBRESOURCE_DATA init{p,0,0};ComPtr<ID3D11Buffer> b;require(device->CreateBuffer(&d,&init,&b));return b;
    };
    auto vb=make(vertices,sizeof(vertices),D3D11_BIND_VERTEX_BUFFER);
    auto ib=make(indices,sizeof(indices),D3D11_BIND_INDEX_BUFFER);
    UINT stride=sizeof(V),offset=0;
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    Scene s;s.materials.push_back({});s.store(1,capture_indexed(ctx.Get(),0,0,3,0,0));s.instances={{1,{},0}};s.build();
    auto hit=s.world.trace({{0,0,0},{0,0,1}});
    if(hit.id<0||hit.t!=2)throw std::runtime_error("capture mismatch");
    std::cout<<"PASS: D3D11 WARP buffers -> mesh -> existing ZERO BVH -> ray hit\n";
    bool fermi=argc==2 && std::string(argv[1])=="--fermi";
    GpuQuery gpu(fermi);
    std::vector<GpuRay> rays{{{0,0,0},0,{0,0,1},0},{{5,0,0},0,{0,0,1},0}};
    auto hits=gpu.trace(s.world,rays);
    for(size_t i=0;i<rays.size();i++){
        auto c=s.world.trace({rays[i].o,rays[i].d});
        if((c.id<0)!=(hits[i].id==0xffffffff)||!std::isfinite(hits[i].distance)||std::abs(c.t-hits[i].distance)>.0005f)
            throw std::runtime_error("GPU intersection mismatch");
    }
    std::cout<<"PASS: generic GPU ray query parity ("<<(fermi?"GTX 570":"WARP")<<")\n";
    return 0;
} catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
