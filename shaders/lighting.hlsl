#include "actor_fade.hlsli"
// The guest supplies homogeneous clip positions before jitter. Both the
// shadow rasterizer and the receiver use camera-relative metres.
Texture2D<float4> color : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float> shadowMap : register(t2);
SamplerState linearClamp : register(s0);
cbuffer Scene : register(b0) {
    float2 size;
    float2 jitter;
    float2 focal;
    float2 destination;
    float4 lightX;
    float4 lightY;
    float4 lightZ;
    float4 worldUp;  // world +Z in view space, camera altitude in w
    float4 haze;     // atmospheric color and extinction per metre
    float4 shadow;   // strength, texel UV, depth per metre, receiver slope scale
};

float3 lightSpace(float3 p) {
    float4 position = float4(p, 1);
    return float3(dot(position, lightX), dot(position, lightY), dot(position, lightZ));
}
float4 castShadow(float4 clipPosition : POSITION) : SV_Position {
    float3 p = float3(clipPosition.xy / focal, clipPosition.w) * .01;
    return float4(lightSpace(p), 1);
}

void fadeShadow(float4 position : SV_Position) {
    actorCoverage(position.xy, destination.x);
}

float3 eyeAt(int2 pixel) {
    float2 ray = ((pixel + .5 - jitter) / size * 2 - 1) * float2(1, -1) / focal;
    return float3(ray, 1) * (.01 / max(1.e-7, depth.Load(int3(pixel, 0))));
}
float3 tangent(int2 pixel, int2 step, float3 p) {
    float3 a = p - eyeAt(pixel - step), b = eyeAt(pixel + step) - p;
    return abs(a.z) < abs(b.z) ? a : b;
}

// Combined bilinear weights of the three PCF taps at -0.85, 0 and +0.85.
float4 shadowWeights(float f) {
    float4 d = float4(-1, 0, 1, 2) - f;
    return saturate(1 - abs(d + .85)) + saturate(1 - abs(d)) + saturate(1 - abs(d - .85));
}
float shadowQuad(float2 uv, float4 reference, float2 wx, float2 wy) {
    // Gather returns BL, BR, TR, TL. Compare in row order before filtering.
    float4 z = shadowMap.GatherRed(linearClamp, uv).wzxy;
    return dot(step(reference, z), wx.xyxy * wy.xxyy);
}
float visibility(int2 pixel, float3 p) {
    float3 q = lightSpace(p);
    float edge = max(abs(q.x), abs(q.y));
    if (edge >= 1 || q.z <= 0 || q.z >= 1) return 1;
    // Pick the closer neighbour on each axis so silhouettes don't inject
    // normals from the background. Bias rises on grazing receivers.
    float3 n = cross(tangent(pixel, int2(1, 0), p), tangent(pixel, int2(0, 1), p));
    n *= (dot(n, p) > 0 ? -1 : 1) * rsqrt(max(dot(n, n), 1.e-18));
    float facing = saturate(-dot(n, lightZ.xyz) / shadow.z);
    if (facing < .06) return 1;
    // Evaluate the receiver plane at each texel centre. Sharing one
    // comparison depth even within a bilinear tap stripes sloped surfaces.
    float2 slope = float2(dot(n, lightX.xyz), -dot(n, lightY.xyz)) * (shadow.w / facing);
    float2 texel = (q.xy * float2(.5, -.5) + .5) / shadow.y - .5;
    float2 f = frac(texel);
    float2 uv = floor(texel) * shadow.y;
    float refZ = q.z - shadow.z * (.022 + .075 * (1 - facing)) - dot(f + 1, slope);
    float4 plane = refZ + float4(0, slope.x, slope.y, slope.x + slope.y);
    float4 wx = shadowWeights(f.x), wy = shadowWeights(f.y);
    float2 stride = float2(2 * shadow.y, 0);
    float light = shadowQuad(uv, plane, wx.xy, wy.xy)
                + shadowQuad(uv + stride.xy, plane + 2 * slope.x, wx.zw, wy.xy)
                + shadowQuad(uv + stride.yx, plane + 2 * slope.y, wx.xy, wy.zw)
                + shadowQuad(uv + stride.xx, plane + 2 * (slope.x + slope.y), wx.zw, wy.zw);
    float weight = smoothstep(.06, .35, facing) * (1 - smoothstep(.8, 1., edge));
    return 1 - shadow.x * weight * saturate(1 - light / 9.);
}

// Average an exponential layer along the eye-to-surface segment. Use the
// near-horizontal limit to avoid cancellation, even for a high camera.
float fogAmount(float distance, float height) {
    float lower = max(0., min(worldUp.w, height));
    float upper = max(0., max(worldUp.w, height));
    float delta = (upper - lower) / 23.;
    float column = exp(-lower / 23.) * (delta < .001 ? 1. : (1. - exp(-delta)) / max(delta, .001));
    float opticalDepth = haze.w * max(0., distance - 9.) * (.26 + .74 * column);
    return .84 * (1 - exp(-opticalDepth));
}
float4 illuminate(float4 pos : SV_Position) : SV_Target {
    int2 pixel = int2(pos.xy);
    float4 c = color.Load(int3(pixel, 0));
    float d = depth.Load(int3(pixel, 0));
    if (d <= 0) return c;
    float3 p = eyeAt(pixel);
    float height = worldUp.w + dot(worldUp.xyz, p);
    // A water draw blends over the seabed without writing reverse depth.
    // Clip below-sea rays to the water plane instead of fogging the seabed.
    if (height < 0 && worldUp.w > 0) {
        p *= worldUp.w / (worldUp.w - height);
        height = 0;
    } else if (shadow.x > 0 && p.z < 75.) {
        c.rgb *= visibility(pixel, p);
    }
    if (haze.w > 0) {
        // The distant skyline blends over the sky shell without writing
        // depth. Keep haze on the horizon but preserve the upper sky gradient.
        float distance = length(p);
        float above = (height - worldUp.w) / max(distance, .01);
        float sky = smoothstep(620., 800., distance) * smoothstep(.015, .26, above);
        c.rgb = lerp(c.rgb, haze.rgb, fogAmount(distance, height) * (1 - sky));
    }
    return c;
}
