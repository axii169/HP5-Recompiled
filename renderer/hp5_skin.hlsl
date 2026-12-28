// HP5 vf0: XYZ in bind space, W = first float4 row in the c32 palette.
ByteAddressBuffer vertices : register(t0);
ByteAddressBuffer priorMesh : register(t2);
Texture2D<float> sceneDepth : register(t1);
cbuffer Pose : register(b0) {
  row_major float4x4 vp, oldVP;
  float2 size, jitter;
  uint stride, vertexCount, swapIndex, hasPriorMesh;
  float4 bones[220], oldBones[220];
}
struct Vertex {
  float4 position : SV_Position;
  float4 prior : TEXCOORD0;
  float valid : TEXCOORD1;
};
uint swapWord(uint v) {
  return (v >> 24) | ((v >> 8) & 0xff00) | ((v << 8) & 0xff0000) | (v << 24);
}
// Reproduce b3 of the original VS. Rows 0..3 are c18..21, 9/10
// are the animation time and wave parameters, 11/12 are c254/255.
float wave(float3 pos,float alpha,bool old) {
  float3 world = old ?
    pos.x*oldBones[0].xyz+pos.y*oldBones[1].xyz+pos.z*oldBones[2].xyz+oldBones[3].xyz :
    pos.x*bones[0].xyz+pos.y*bones[1].xyz+pos.z*bones[2].xyz+bones[3].xyz;
  float4 params=old?oldBones[10]:bones[10];
  float time=old?oldBones[9].x:bones[9].x;
  float phase=time*params.x*lerp(1,alpha,params.w)+dot(world,float3(1,1,1))*params.z;
  return alpha*params.y*sin(frac(phase*bones[12].w+bones[12].x)*bones[11].y+bones[11].x);
}
Vertex vsMain(uint index : SV_VertexID) {
  Vertex result = (Vertex)0;
  if (swapIndex) index = ((index & 255) << 8) | (index >> 8);
  if (index >= vertexCount) return result;
  uint4 bits = vertices.Load4(index * stride);
  bits = (bits >> 24) | ((bits >> 8) & 0xff00) | ((bits << 8) & 0xff0000) | (bits << 24);
  float4 v = asfloat(bits);
  if(hasPriorMesh>=2){
    bool instance=hasPriorMesh==3;
    float3 pos=v.xyz;
    if(instance){
      uint3 xyz=priorMesh.Load3(index*32);
      pos=asfloat(uint3(swapWord(xyz.x),swapWord(xyz.y),swapWord(xyz.z)));
    }
    float alpha=float((instance?bits.x:bits.w)>>24)/255;
    uint normal=swapWord(vertices.Load(index*stride+(instance?4:16)));
    float3 axis=max(float3(int(normal<<22)>>22,int(normal<<12)>>22,int(normal<<2)>>22)/511.,-1.);
    result.position=mul(float4(pos+axis*wave(pos,alpha,false),1),vp);
    result.prior=mul(float4(pos+axis*wave(pos,alpha,true),1),oldVP);
    result.valid=1;
    return result;
  }
  if (!(v.w >= 0 && v.w <= 216 && frac(v.w * .25) == 0)) return result;
  uint i = uint(v.w);
  float3 a = v.x*bones[i].xyz + v.y*bones[i+1].xyz + v.z*bones[i+2].xyz + bones[i+3].xyz;
  float4 prev = v;
  if (hasPriorMesh) {
    uint4 raw = priorMesh.Load4(index * 16);
    prev = asfloat((raw >> 24) | ((raw >> 8) & 0xff00) | ((raw << 8) & 0xff0000) | (raw << 24));
    if (prev.w != v.w || !(distance(prev.xyz,v.xyz)<.15)) return result;
  }
  float3 b = prev.x*oldBones[i].xyz + prev.y*oldBones[i+1].xyz + prev.z*oldBones[i+2].xyz + oldBones[i+3].xyz;
  result.position = mul(float4(a,1),vp);
  result.prior = mul(float4(b,1),oldVP);
  result.valid = dot(a-b,a-b) < .64 ? 1 : 0;
  return result;
}
float2 psMain(Vertex v) : SV_Target {
  float z = sceneDepth[int2(v.position.xy)];
  // The host D24FS8 path may quantize the last few bits.
  if (v.valid < .9999 || v.prior.w <= 0 || z <= 0 ||
      abs(v.position.z-z) > max(1e-8,z*.00015)) discard;
  float2 q = (v.prior.xy/v.prior.w*float2(.5,-.5)+.5)*size;
  if (any(q<0) || any(q>=size)) discard;
  return q-v.position.xy+jitter;
}
