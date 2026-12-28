// View-space GTAO. Each group evaluates 8x8 horizons on a half-resolution
// grid, including a halo for the depth-aware reconstruction of 12x12 pixels.
Texture2D<float4> scene : register(t0);
Texture2D<float> depth : register(t1);
RWTexture2D<float4> result : register(u0);
cbuffer Projection : register(b0) {
    int2 size; float a, b; float pixelScale;
}
float linearZ(int2 p) {
    float d = depth[clamp(p, 0, size-1)];
    return d > 0 ? b / max(d-a, 1e-7) : 1e7;
}
float3 position(int2 p) {
    return float3((float2(p)+.5-.5*size)*pixelScale,1)*linearZ(p);
}
float3 tangent(int2 p, float3 c, int2 delta) {
    float3 f = position(p+delta)-c;
    float3 r = c-position(p-delta);
    return abs(f.z) < abs(r.z) ? f : r;
}
float horizon(int2 p, float3 c, float3 eye, float2 axis, float span, float invRadius2) {
    float high = -1;
    [unroll] for (int i=1; i<=5; ++i) {
        int2 q = p + int2(round(axis*(1+span*(i*i*.04))));
        float3 v = position(q) - c;
        float d = max(dot(v,v), 1e-10);
        float cosH = dot(v,eye)*rsqrt(d);
        high = max(high, lerp(cosH, -1, saturate(d*invRadius2)));
    }
    return acos(clamp(high-.015,-1,1));
}
float occlusion(int2 p, float3 c) {
    // Use the near plane to express the falloff in the game's camera units.
    float radius = 6*abs(b);
    float span = min(.065*size.y, radius/(c.z*pixelScale));
    // A depth-derived normal follows individual face triangles on close
    // shots. Fade by the visible height in metres, preserving distant AO.
    float weight = smoothstep(1.05,2.25,c.z*pixelScale*size.y);

    float3 n = cross(tangent(p,c,int2(0,1)),tangent(p,c,int2(1,0)));
    n *= rsqrt(max(dot(n,n),1e-24));
    float3 eye = -normalize(c);
    float visible = 0;
    // No frame-varying noise: the same pass also runs without temporal AA.
    [unroll] for (int s=0; s<3; ++s) {
        float phi = (s+.5*(((p.x>>1)+(p.y>>1))&1))*1.04719755;
        float2 axis = float2(cos(phi),sin(phi));
        float3 side = normalize(cross(eye,float3(axis,0)));
        float3 planeN = n - dot(side,n)*side;
        float len = max(.0001,length(planeN));
        float cosN = saturate(dot(planeN,eye)/len);
        float angle = acos(cosN)*sign(dot(planeN,cross(side,eye)));
        float2 h = float2(-horizon(p,c,eye,-axis,span,1/(radius*radius)),
                            horizon(p,c,eye, axis,span,1/(radius*radius)));
        h = angle+clamp(h-angle,-1.57079633,1.57079633);
        float2 arc = cosN + 2*h*sin(angle) - cos(2*h-angle);
        visible += .25*len*(arc.x+arc.y);
    }
    return weight*saturate(1-visible/3)*saturate(span-1.5);
}
groupshared float2 samples[8][8];
[numthreads(8,8,1)]
void main(uint3 group:SV_GroupID, uint3 thread:SV_GroupThreadID) {
    int2 t = thread.xy;
    int2 p = int2(group.xy)*12+2*(t-1);
    int2 q = clamp(p,1,size-2);
    float3 c = position(q);
    samples[t.y][t.x] = float2(occlusion(q,c),c.z);
    GroupMemoryBarrierWithGroupSync();
    if (any(t<1) || any(t>6)) return;
    [unroll] for(int i=0;i<4;++i) {
        int2 off = int2(i&1,i>>1);
        int2 pixel = p+off;
        if(any(pixel>=size)) continue;
        float z = linearZ(pixel);
        float2 sum = 0;
        [unroll] for(int y=-1;y<=1;++y)
        [unroll] for(int x=-1;x<=1;++x) {
            float2 v = samples[t.y+y][t.x+x];
            float2 d = float2(x,y)-.5*off;
            float w = exp2(-dot(d,d)-abs(v.y-z)*100/z);
            sum += float2(v.x,1)*w;
        }
        float4 color = scene[pixel];
        color.rgb *= 1-.52*sum.x/max(.05,sum.y);
        result[pixel] = color;
    }
}
