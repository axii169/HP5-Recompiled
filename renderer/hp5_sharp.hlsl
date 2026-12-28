// Contrast-limited sharpen, applied to the resolved scene before UI.
// Limit each channel to the local range to avoid halos along silhouettes.
Texture2D<float4> resolved : register(t0);
RWTexture2D<float4> result : register(u0);
cbuffer Settings : register(b0) { int2 size; uint strength; }
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) {
  int2 p=id.xy;
  if(any(p>=size)) return;
  float4 c=resolved[p];
  float3 n=resolved[max(p-int2(0,1),0)].rgb;
  float3 w=resolved[max(p-int2(1,0),0)].rgb;
  float3 e=resolved[min(p+int2(1,0),size-1)].rgb;
  float3 s=resolved[min(p+int2(0,1),size-1)].rgb;
  float3 lo=min(c.rgb,min(min(n,s),min(w,e)));
  float3 hi=max(c.rgb,max(max(n,s),max(w,e)));
  float contrast=max(max(hi.x-lo.x,hi.y-lo.y),hi.z-lo.z);
  float gain=strength*.01*smoothstep(.008,.045,contrast)*(1-.75*smoothstep(.2,.8,contrast));
  result[p]=float4(clamp(c.rgb+gain*(c.rgb-.25*(n+s+w+e)),lo,hi),c.a);
}
