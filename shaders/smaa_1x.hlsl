// A fullscreen triangle supplies pixel centers through SV_Position. Compute
// the reference offsets here so that all three passes share the same VS.
cbuffer Frame : register(b0) {
    float4 metrics; // 1/w, 1/h, w, h
}
#define SMAA_RT_METRICS metrics
#define SMAA_HLSL_4
#define SMAA_PRESET_ULTRA
#include "SMAA.hlsl"

Texture2D scene : register(t0);
Texture2D edges : register(t1);
Texture2D area : register(t2);
Texture2D search : register(t3);
Texture2D sceneSrgb : register(t4);
Texture2D weights : register(t5);

float2 detect(float4 position : SV_Position) : SV_Target {
    float2 uv = position.xy * metrics.xy;
    float4 offset[3];
    SMAAEdgeDetectionVS(uv, offset);
    return SMAAColorEdgeDetectionPS(uv, offset, scene);
}

float4 calculate(float4 position : SV_Position) : SV_Target {
    float2 uv = position.xy * metrics.xy;
    float2 pixel;
    float4 offset[3];
    SMAABlendingWeightCalculationVS(uv, pixel, offset);
    // SMAA 1x uses the unjittered area table for all four directions.
    return SMAABlendingWeightCalculationPS(uv, pixel, offset, edges, area, search, float4(0, 0, 0, 0));
}

float4 blend(float4 position : SV_Position) : SV_Target {
    float2 uv = position.xy * metrics.xy;
    float4 offset;
    SMAANeighborhoodBlendingVS(uv, offset);
    return SMAANeighborhoodBlendingPS(uv, offset, sceneSrgb, weights);
}
