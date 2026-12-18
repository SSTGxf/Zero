Texture2D<float4> scene : register(t0);
Texture2D<float4> delta : register(t1);
SamplerState linearClamp : register(s0);
float4 vs(uint id:SV_VertexID):SV_Position {
    return float4(id==2?3:-1,id==1?3:-1,0,1);
}
float4 ps(float4 p:SV_Position):SV_Target {
    uint w,h;scene.GetDimensions(w,h);
    float4 src=scene.Load(int3(int2(p.xy),0));
    float3 change=delta.SampleLevel(linearClamp,p.xy/float2(w,h),0).rgb;
    return float4(saturate(src.rgb+clamp(change,-.25,.25)),src.a);
}
