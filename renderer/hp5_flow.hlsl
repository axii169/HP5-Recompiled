// Current to previous in pixels. Search one patch per group, reject occlusions per pixel.
Texture2D<float4> scene : register(t0);
Texture2D<float> z : register(t1);
Texture2D<float4> previous : register(t2);
Texture2D<float2> skinMotion : register(t3);
RWTexture2D<float4> color : register(u0);
RWTexture2D<float> depth : register(u1);
RWTexture2D<float2> velocity : register(u2);
RWTexture2D<float> reactive : register(u3);
cbuffer Info : register(b0) {
 int2 size; int reset; int hasCamera;
 float2 jitterDelta; float2 jitter;
 row_major float4x4 toPrevious;
}
float3 historyAt(float2 q){
 int2 p=int2(floor(q)); float2 f=frac(q);
 int2 b=min(p+1,size-1);
 return lerp(lerp(previous[p].rgb,previous[int2(b.x,p.y)].rgb,f.x),
             lerp(previous[int2(p.x,b.y)].rgb,previous[b].rgb,f.x),f.y);
}
groupshared uint minimum;
groupshared int2 best;
int2 bound(int2 p) { return clamp(p,0,size-1); }
[numthreads(8,8,1)]
void main(uint3 id:SV_DispatchThreadID, uint k:SV_GroupIndex, uint3 group:SV_GroupID) {
 int2 p=id.xy;
 float4 c=scene[p];
 color[p]=c;
 depth[p]=z[p];
 if(reset) { velocity[p]=0; reactive[p]=1; return; }
 if(k==0) { best=0; minimum=0xffffffff; }
 GroupMemoryBarrierWithGroupSync();
 // Parallel coarse-to-fine block matching. Penalize drift in untextured areas.
 for(int step=6; step>=1; step/=2) {
   int2 off=best+(int2(k%8,k/8)-3)*step;
   float cost=0.0015*length(float2(off));
   [unroll] for(int j=0;j<3;j++) [unroll] for(int i=0;i<3;i++) {
     int2 q=bound(int2(group.xy)*8+4+(int2(i,j)-1)*(step+1));
     cost+=dot(abs(scene[q].rgb-previous[bound(q+off)].rgb),float3(.25,.5,.25));
   }
   InterlockedMin(minimum,(asuint(cost) & 0xffffffc0u) | k);
   GroupMemoryBarrierWithGroupSync();
   if(k==0) {
     uint winner=minimum & 63u;
     minimum=0xffffffff;
     best+=(int2(winner%8,winner/8)-3)*step;
   }
   GroupMemoryBarrierWithGroupSync();
 }
 float mismatch=length(previous[bound(p+best)].rgb-c.rgb);
 float still=length(previous[p].rgb-c.rgb);
 bool stationary=all(best==0) || still<mismatch*.5;
 if(stationary) mismatch=still;

 // A subsample shift can change a thin edge by a large amount even
 // when the surface is still. Distinguish it from a new luminous layer.
 float3 n=scene[bound(p+int2(0,-1))].rgb, s=scene[bound(p+int2(0,1))].rgb;
 float3 l=scene[bound(p+int2(-1,0))].rgb, r=scene[bound(p+int2(1,0))].rgb;
 float3 lo=min(c.rgb,min(min(n,s),min(l,r)));
 float3 hi=max(c.rgb,max(max(n,s),max(l,r)));
 float contrast=length(hi-lo);
 float2 motion=stationary?float2(0,0):float2(best)+jitterDelta;
 if(hasCamera){
   // Remove viewport jitter before unprojecting the actual host depth.
   float2 origin=float2(p)+.5-jitter;
   float2 ndc=(origin/size-.5)*float2(2,-2);
   float4 old=mul(float4(ndc,z[p],1),toPrevious);
   float2 delta=(old.xy/max(old.w,1e-6)-ndc)*float2(.5,-.5)*size;
   float2 q=float2(p)+delta-jitterDelta;
   if(old.w<=0 || any(q<0) || any(q>size-1)){
     velocity[p]=0; reactive[p]=1; return;
   }
   float3 oldColor=historyAt(q);
   float cameraError=length(oldColor-c.rgb);
   float residual=length(oldColor-clamp(oldColor,lo,hi));
   // Only override the geometric vector for strong evidence of independent motion.
   bool dynamicPixel=cameraError>.075 && mismatch+.035<cameraError*.7 &&
       length(motion-delta)>1.25 && (residual>.045 || cameraError>.18+.38*contrast);
   if(!dynamicPixel){
     motion=delta;
     mismatch=cameraError;
   }
 }

 if(hasCamera & 2){
   float2 skeletal=skinMotion[p];
   if(skeletal.x<65000){
     float2 q=float2(p)+skeletal-jitterDelta;
     float3 err=historyAt(clamp(q,0,size-1))-c.rgb;
     // At disocclusions or mistaken pose matches, keep the hybrid estimate
     // only when it gives a substantially better match at a distant point.
     bool accept=all(q>=0) && all(q<=size-1);
     if(accept && length(skeletal-motion)>4.0){
       float2 alt=float2(p)+motion-jitterDelta;
       if(all(alt>=0) && all(alt<=size-1)){
         float3 altErr=historyAt(alt)-c.rgb;
         accept=dot(abs(err)-abs(altErr),float3(1,1,1))<=.075;
       }
     }
     if(accept){
       motion=skeletal;
       mismatch=length(err);
     }
   }
 }
 velocity[p]=motion;
 // Transparent glows and particles need not write depth. Compare both
 // the projected colour and local range to reject disappearing trails.
 float2 at=float2(p)+motion-jitterDelta;
 if(any(at<0) || any(at>size-1)){reactive[p]=1;return;}
 float3 past=historyAt(at);
 float outside=length(past-clamp(past,lo,hi));
 float deltaRGB=length(c.rgb-past);
 float edge=smoothstep(.04,.31,contrast);
 float unstable=saturate((deltaRGB-.035)*4.0);
 float reject=saturate((outside-.015)*6.0);
 // Retain history on thin geometry, but not bright transient highlights.
 float flash=smoothstep(.30,.75,deltaRGB)*smoothstep(.65,.97,max(max(c.r,past.r),max(max(c.g,past.g),max(c.b,past.b))));
 reactive[p]=max(reject,max(unstable*(1-.65*edge),flash));
}
