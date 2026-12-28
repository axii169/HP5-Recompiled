// SMAA 1x reference passes adapted to the Xenos D3D12 swap compute path.
cbuffer Frame : register(b0) {
  uint2 size;
  float2 inverse_size;
};

#define SMAA_CUSTOM_SL
SamplerState LinearSampler : register(s0);
SamplerState PointSampler : register(s1);
#define SMAATexture2D(tex) Texture2D tex
#define SMAATexturePass2D(tex) tex
#define SMAASampleLevelZero(tex, uv) tex.SampleLevel(LinearSampler, uv, 0)
#define SMAASampleLevelZeroPoint(tex, uv) tex.SampleLevel(PointSampler, uv, 0)
#define SMAASampleLevelZeroOffset(tex, uv, offset) tex.SampleLevel(LinearSampler, uv, 0, offset)
#define SMAASample(tex, uv) SMAASampleLevelZero(tex, uv)
#define SMAASamplePoint(tex, uv) SMAASampleLevelZeroPoint(tex, uv)
#define SMAASampleOffset(tex, uv, offset) SMAASampleLevelZeroOffset(tex, uv, offset)
#define SMAA_FLATTEN [flatten]
#define SMAA_BRANCH [branch]
#define SMAA_PRESET_HIGH
#define SMAA_RT_METRICS float4(inverse_size, float2(size))
// Compute invocations write zero on pixels a raster pass would discard.
#define discard return float2(0.0, 0.0)
#include "SMAA.hlsl"
#undef discard

Texture2D color_tex : register(t0);
Texture2D edge_tex : register(t1);
Texture2D weight_tex : register(t2);
Texture2D area_tex : register(t3);
Texture2D search_tex : register(t4);
RWTexture2D<float4> result_tex : register(u0);

[numthreads(16, 8, 1)]
void Edges(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= size)) return;
  const float2 uv = (float2(id.xy) + 0.5) * inverse_size;
  float4 offsets[3];
  SMAAEdgeDetectionVS(uv, offsets);
  result_tex[id.xy] = float4(SMAALumaEdgeDetectionPS(uv, offsets, color_tex), 0.0, 0.0);
}

[numthreads(16, 8, 1)]
void Weights(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= size)) return;
  const float2 uv = (float2(id.xy) + 0.5) * inverse_size;
  float2 pixel;
  float4 offsets[3];
  SMAABlendingWeightCalculationVS(uv, pixel, offsets);
  result_tex[id.xy] = SMAABlendingWeightCalculationPS(uv, pixel, offsets, edge_tex, area_tex,
                                                    search_tex, float4(0, 0, 0, 0));
}

[numthreads(16, 8, 1)]
void Blend(uint3 id : SV_DispatchThreadID) {
  if (any(id.xy >= size)) return;
  const float2 uv = (float2(id.xy) + 0.5) * inverse_size;
  float4 offset;
  SMAANeighborhoodBlendingVS(uv, offset);
  result_tex[id.xy] = float4(SMAANeighborhoodBlendingPS(uv, offset, color_tex, weight_tex).rgb, 1);
}

