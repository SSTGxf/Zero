#pragma once
// Included after the reference renderer in rt.cpp.
namespace rt {
// Partition each source face into disjoint pieces. Cutting the longest
// edge in proportion to the two leaf counts gives equal-area children
// at the leaves, even when the target is not a power of two.
void subdivide(World& out,V a,V b,V c,const Tri& src,int count) {
    if(count==1) {
        V e=b-a,f=c-a,n=cross(e,f);
        if(!(dot(n,n)>0)) throw std::runtime_error("Degenerate subdivision");
        out.tris.push_back({a,e,f,src.n,(a+b+c)*(1.f/3),src.material});
        return;
    }
    auto length2=[](V v){return dot(v,v);};
    float ab=length2(b-a),bc=length2(c-b),ca=length2(a-c);
    if(bc>ab && bc>=ca) {V tmp=a;a=b;b=c;c=tmp;}
    else if(ca>ab && ca>bc) {V tmp=a;a=c;c=b;b=tmp;}
    int left=count/2;
    V p=mix(a,b,float(left)/float(count));
    subdivide(out,a,p,c,src,left);
    subdivide(out,p,b,c,src,count-left);
}
constexpr int target=1000000;
void make_dense(const World& original,World& dense,double& generate,double& buildTime) {
    auto start=Clock::now();
    dense.tris.reserve(target);
    auto area=[](const Tri& t){auto n=cross(t.e,t.f);return sqrt(double(dot(n,n)));};
    double sum=0,acc=0;
    for(auto& t:original.tris) sum+=area(t);
    int prev=0;
    for(auto& t:original.tris) {
        acc+=area(t);
        int total=int(std::round((target-int(original.tris.size()))*(acc/sum)));
        subdivide(dense,t.a,t.a+t.e,t.a+t.f,t,1+total-prev);
        prev=total;
    }
    if(dense.tris.size()!=target) throw std::runtime_error("Triangle count mismatch");
    generate=elapsed(start);
    start=Clock::now();
    dense.build(0,target);
    buildTime=elapsed(start);
}

void scale_test(const World& original) {
    World dense;
    double generate=0,buildTime=0;
    make_dense(original,dense,generate,buildTime);
    auto start=Clock::now();
    std::cerr<<"Built "<<target<<" triangles in "<<buildTime<<" s (BVH)\n";
    Camera camera({},1280,720);
    unsigned seed=3800;
    for(int i=0;i<4096;i++) {
        auto ray=camera.ray(rnd(seed)*1280,rnd(seed)*720);
        auto a=reference(original,ray,farClip),b=dense.trace(ray);
        float limit=.1f+20*rnd(seed);
        if((a.id<0)!=(b.id<0) || fabsf(a.t-b.t)>.0005f*max(1.f,a.t) ||
            (a.t<limit)!=(dense.trace<true>(ray,limit).id>=0))
            throw std::runtime_error("Dense scalar check failed at "+std::to_string(i));
    }
    std::vector<unsigned char> seen(target);
    unsigned changed=0,visible=0;
    for(int y=0;y<720;y++) for(int x=0;x<1280;x++) {
        auto ray=camera.ray(x+.5f,y+.5f);
        auto a=original.trace(ray),b=dense.trace(ray);
        if(b.id>=0) {seen[b.id]=1;visible++;}
        if((a.id<0)!=(b.id<0) || fabsf(a.t-b.t)>.0005f*max(1.f,a.t)) changed++;
    }
    if(changed>92) throw std::runtime_error("More than 0.01% of primary depths changed");
    std::cout<<std::fixed<<std::setprecision(4)<<"{\"base_triangles\":"<<original.tris.size()
        <<",\"dense_triangles\":"<<target<<",\"generation_s\":"<<generate<<",\"bvh_s\":"<<buildTime
        <<",\"wide_nodes\":"<<dense.wide.size()<<",\"visible_pixels\":"<<visible
        <<",\"distinct_primary_triangles\":"<<std::count(seen.begin(),seen.end(),1)
        <<",\"depth_outliers\":"<<changed<<",\"runs\":[";
    auto cores=placement(true);
    int physical=int(placement().size()),all=int(cores.size());
    bool comma=false;
    for(int width:{640,1280}) for(auto pass:{Pass::image,Pass::shadow}) {
        Frame frame(width,width*9/16);
        uint64_t hashes[2]{};
        for(int workers=physical;workers<=all;workers+=max(1,all-physical)) {
            if(workers!=all && (width==640 || pass==Pass::shadow)) continue;
            if(width==640 && pass==Pass::shadow) continue;
            for(int round=0;round<3;round++) for(int order=0;order<2;order++) {
                int big=order^(round%2);
                Renderer renderer(big?dense:original,frame,cores,workers);
                Counts rays=renderer.render({},pass);
                if(!hashes[big]) hashes[big]=frame.hash();
                if(frame.hash()!=hashes[big]) throw std::runtime_error("Worker mismatch");
                std::vector<double> times;
                start=Clock::now();
                do {
                    auto t=Clock::now();
                    auto c=renderer.render({},pass);
                    times.push_back(elapsed(t)*1000);
                    if(c.total()!=rays.total()) throw std::runtime_error("Ray count changed");
                } while(elapsed(start)<1.25 || times.size()<10);
                double sec=elapsed(start);
                if(frame.hash()!=hashes[big]) throw std::runtime_error("Unstable image");
                std::sort(times.begin(),times.end());
                double fps=double(times.size())/sec;
                const char* label=pass==Pass::image?"shaded":"shadow";
                std::cerr<<label<<" "<<width<<" "<<workers<<" threads "<<(big?target:int(original.tris.size()))<<" tris "<<fps<<" frames/s\n";
                if(comma) std::cout<<",";
                comma=true;
                std::cout<<"{\"width\":"<<width<<",\"workers\":"<<workers<<",\"pass\":\""<<label
                    <<"\",\"round\":"<<round+1<<",\"triangles\":"<<(big?target:int(original.tris.size()))
                    <<",\"frames\":"<<times.size()<<",\"seconds\":"<<sec<<",\"fps\":"<<fps
                    <<",\"p95_ms\":"<<times[(times.size()*95-1)/100]<<",\"mrays_s\":"<<fps*double(rays.total())/1.e6<<"}";
            }
        }
    }
    std::cout<<"]}\n";
}
}
