// HP5 world post-processing. All scene loads are clamped to the visible
// viewport, not to the larger backing texture. UI is composited later.
Texture2D<float4> scene : register(t0);
Texture2D<float> depth : register(t1);
RWTexture2D<float4> result : register(u0);
RWTexture2D<float> focus : register(u1);
SamplerState bilinear : register(s0);
cbuffer Frame : register(b0) {
    int2 size; uint effects; uint reset;
    float a, b, blend, pad;
    float2 uvScale;
}
float3 sampleScene(float2 p) {
    return scene.SampleLevel(bilinear,(clamp(p,0,size-1)+.5)*uvScale,0).rgb;
}
float invZ(int2 p) { return max(0,(depth[p]-a)/b); }
// Robust near percentile, with a wide enough sample area for off-centre
// faces. Track it in diopters on the GPU. Never carry focus across a cut.
groupshared float distances[128];
[numthreads(16,8,1)]
void autofocus(uint3 id:SV_DispatchThreadID,uint k:SV_GroupIndex) {
    float2 uv=float2(.08,.24)+(float2(id.xy)+.5)*float2(.84/16,.46/8);
    distances[k]=min(invZ(int2(uv*size)),2);
    GroupMemoryBarrierWithGroupSync();
    [loop] for(uint n=2;n<=128;n*=2) {
        [loop] for(uint m=n>>1;m;m>>=1) {
            float x=distances[k], y=distances[k^m];
            GroupMemoryBarrierWithGroupSync();
            distances[k]=((k&m)!=0)==((k&n)!=0)?min(x,y):max(x,y);
            GroupMemoryBarrierWithGroupSync();
        }
    }
    if(k==0) {
        float target=(distances[106]+distances[110]+distances[114])/3;
        float prior=reset ? target : focus[int2(0,0)];
        focus[int2(0,0)]=lerp(prior,target,blend);
    }
}
float3 defocus(int2 p,float3 center) {
    float plane=focus[int2(0,0)];
    float z=invZ(p);
    float separation=(plane-z)/max(.001,plane);
    float coc=smoothstep(.50,.90,separation)*smoothstep(.16,.52,plane);
    float radius=coc*(size.y*.0068);
    [branch] if(radius>=.45) {
        float3 sum=center;
        float norm=1;
        // Golden-angle disk. Reject foreground samples at silhouettes.
        float2 dir=float2(1,0);
        [unroll] for(int i=0;i<32;i++) {
            dir=float2(-.737369*dir.x-.675490*dir.y,.675490*dir.x-.737369*dir.y);
            float2 q=clamp(float2(p)+dir*radius*sqrt((i+.5)/32.),0,size-1);
            float weight=1-smoothstep(.06,.22,(invZ(int2(q+.5))-z)/max(plane,.001));
            sum+=sampleScene(q)*weight;
            norm+=weight;
        }
        center=lerp(center,sum/norm,smoothstep(.45,1.7,radius));
    }
    return center;
}
float3 grade(float3 c) {
    float y=dot(c,float3(.2126,.7152,.0722));
    float3 film=lerp(y.xxx,c,.92);
    film+=.19*(smoothstep(0,1,film)-film);
    float3 tint=lerp(float3(-.019,.016,.046),float3(.048,.012,-.028),smoothstep(.23,.74,y));
    return saturate(film+tint*(4*y*(1-y)));
}
[numthreads(8,8,1)]
void composite(uint3 id:SV_DispatchThreadID) {
    int2 p=id.xy;
    float4 src=scene[p];
    float3 c=src.rgb;
    if(effects&2) c=defocus(p,c);
    if(effects&8) c=grade(c);
    result[p]=float4(c,src.a);
}
