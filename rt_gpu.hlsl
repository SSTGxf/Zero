// DirectCompute / shader model 5. CPU scene buffers are uploaded once.
struct Node { float3 lo; uint skip; float3 hi; uint leaf; };
struct Face { float3 a; uint material; float3 e; float pad; float3 f; float pad2; float3 n; float pad3; };
StructuredBuffer<Node> nodes : register(t0);
StructuredBuffer<Face> faces : register(t1);
RWStructuredBuffer<uint> outputPixels : register(u0);
cbuffer Camera : register(b0) {
    float3 eye; uint width;
    float3 forward; uint height;
    float3 right; float scale;
    float3 up; uint mode;
    float3 sun; uint endNode;
};
static const uint MISS=0xffffffff;
static const float3 colors[8]={
    float3(.68,.48,.31),float3(.72,.195,.088),float3(.95,.79,.59),float3(.32,.14,.05),
    float3(.012,.20,.22),float3(.09,.108,.13),float3(.028,.047,.056),float3(.85,.40,.083)
};

uint traceRay(float3 origin,float3 dir,bool shadow,out float closest) {
    float3 inverse=1.0/(abs(dir)<1e-20?1e-20:dir);
    closest=10000.0;
    uint id=MISS;
    uint i=0;
    // A miss jumps past the whole subtree. Leaves encode first index and count.
    [loop] while(i<endNode) {
#if GROUP_LEAVES
        // Reconverge lanes at a leaf before testing triangles.
        uint leaf=0;
        [loop] while(i<endNode && leaf==0) {
            Node box=nodes[i];
            float3 a=(box.lo-origin)*inverse,b=(box.hi-origin)*inverse;
            float3 l=min(a,b),h=max(a,b);
            bool hit=max(max(l.x,l.y),max(l.z,0))<=min(min(h.x,h.y),min(h.z,closest));
            leaf=hit?box.leaf:0;
            i=hit?i+1:box.skip;
        }
        if(!leaf) break;
#else
        Node box=nodes[i];
        float3 a=(box.lo-origin)*inverse,b=(box.hi-origin)*inverse;
        float3 l=min(a,b),h=max(a,b);
        if(max(max(l.x,l.y),max(l.z,0))>min(min(h.x,h.y),min(h.z,closest))) {
            i=box.skip;
            continue;
        }
        i++;
        if(!box.leaf) continue;
        uint leaf=box.leaf;
#endif
        uint first=leaf>>4;
        uint end=first+(leaf&15);
        [loop] for(uint j=first;j<end;j++) {
            Face face=faces[j];
            float3 p=cross(dir,face.f);
            float det=dot(face.e,p);
            float3 s=origin-face.a;
            float3 q=cross(s,face.e);
            float3 uvt=float3(dot(s,p),dot(dir,q),dot(face.f,q))/det;
            if(abs(det)>1e-9 && min(uvt.x,uvt.y)>=-1e-6 && uvt.x+uvt.y<=1.000001
               && uvt.z>.0003 && uvt.z<closest) {
                closest=uvt.z;
                id=j;
                if(shadow) return id;
            }
        }
    }
    return id;
}
float3 sky(float3 d) {
    if(d.y<-.012)
        return lerp(float3(.09,.42,.49),float3(.50,.86,.89),saturate(1+6*d.y))+.02*sin(4/d.y+23*d.x);
    if(d.y<.15) {
        float ridge=.045+.035*sin(13*d.x+5*d.z)+.012*sin(37*d.z-24*d.x)+.005*sin(91*d.x);
        if(d.y<ridge) return lerp(float3(.55,.74,.79),float3(.28,.47,.59),saturate(9*d.y));
    }
    return lerp(float3(1.50,1.30,1.02),float3(.04,.30,.67),saturate(1-exp(-5*max(0,d.y))));
}
#ifndef GROUP_Y
#define GROUP_Y 8
#endif
[numthreads(8,GROUP_Y,1)]
void main(uint3 tid:SV_DispatchThreadID) {
    if(tid.x>=width || tid.y>=height) return;
    uint index=tid.y*width+tid.x;
    float2 xy=float2(tid.xy)+.5;
    float t;
    if(mode==1) {
        float3 start=float3(xy.x*7/width-3.5,.17,xy.y*12/height-5);
        outputPixels[index]=traceRay(start,sun,true,t)!=MISS?1:0;
        return;
    }
    float3 ray=normalize(forward+right*((xy.x-.5*width)*scale)+up*((.5*height-xy.y)*scale));
    float3 origin=eye;
    float3 result=0;
    float weight=1;
    uint count=0;
    [loop] for(uint depth=0;depth<2;depth++) {
        count++;
        uint id=traceRay(origin,ray,false,t);
        if(mode==0) {outputPixels[index]=asuint(t);return;}
        if(id==MISS) {result+=weight*sky(ray);break;}
        float3 p=origin+ray*t;
        uint m=faces[id].material;
        float3 n=m==5?normalize(p-float3(0,1.53,2.1)):faces[id].n;
        if(dot(n,ray)>0) n=-n;
        if(m==4) n=normalize(float3(.012*sin(17*p.x+3*p.z),1,.018*cos(26*p.z+5*p.x)+.009*sin(60*p.z)));
        origin=p+n*.002;
        float3 base=colors[m];
        if(m==0 && min(abs(p.x-round(p.x)),abs(p.z-round(p.z)))<.006) base*=.62;
        float direct=max(0,dot(n,sun));
        if(direct>0) {
            count++;
            if(traceRay(origin,sun,true,t)!=MISS) direct=0;
        }
        float3 ambient=lerp(float3(.43,.23,.16),float3(.27,.42,.59),n.y*.5+.5);
        float3 color=base*(ambient+float3(2.5,2.12,1.58)*direct);
        if(depth==0 && (m==5 || m==4 || m==7)) {
            float f=1+dot(n,ray);
            float w=m==5?.97:m==7?.45:.32+.63*f*f*f;
            result+=weight*(1-w)*color;
            weight=w;
            ray=reflect(ray,n);
        } else {result+=weight*color;break;}
    }
    float3 x=result*.72;
    uint3 rgb=uint3(255.99*sqrt(saturate(x*(2.51*x+.03)/(x*(2.43*x+.59)+.14))));
    outputPixels[index]=(count<<24)|(rgb.x<<16)|(rgb.y<<8)|rgb.z;
}
