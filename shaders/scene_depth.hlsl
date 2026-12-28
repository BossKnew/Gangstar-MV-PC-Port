#include "water.hlsli"
cbuffer Temporal : register(b0) {
    float4 prevX, prevY, prevW;
    float2 renderSize, jitter;
    float2 outputSize;
    uint history, mode;
    uint margin, panelWidth, panelHeight, reprojectWater;
    WaterView water;
};
float2 cameraMotion(float2 pos, float z) {
    float2 scale = float2(.5, -.5) * renderSize;
    float2 current = pos - jitter - .5 * renderSize;
    float4 location = float4(current / scale, 1, z);
    float w = dot(prevW, location);
    float2 prev = float2(dot(prevX, location), dot(prevY, location)) / max(w, .001);
    return w > .001 ? clamp(prev * scale - current, -renderSize, renderSize) : 0;
}

#ifdef DEPTH_nearest
Texture2DMS<float, 4> depth : register(t0);
float ps_main(float4 pos : SV_Position) : SV_Target {
    int2 xy = int2(pos.xy);
    // Reverse Z. Uncovered samples are zero and cannot hide the foreground.
    return max(max(depth.Load(xy, 0), depth.Load(xy, 1)),
               max(depth.Load(xy, 2), depth.Load(xy, 3)));
}
#elif !defined(DEPTH_view)
#ifdef DEPTH_resolve
Texture2DMS<float, 4> depth : register(t0);
Texture2DMS<float2, 4> vectors : register(t1);
#else
Texture2D<float> depth : register(t0);
Texture2D<float2> vectors : register(t1);
Texture2D<float4> material : register(t2);
#endif
struct Resolved {
    float z : SV_Target0;
    float2 velocity : SV_Target1;
};
Resolved ps_main(float4 pos : SV_Position) {
    Resolved o;
    int2 xy = int2(pos.xy);
#ifdef DEPTH_resolve
    // Depth and velocity must come from the same nearest covered sample.
    uint selected = 0;
    o.z = depth.Load(xy, 0);
    [unroll] for (uint s = 1; s < 4; ++s) {
        float d = depth.Load(xy, s);
        if (d > o.z) { o.z = d; selected = s; }
    }
    float2 measured = vectors.Load(xy, selected);
#else
    o.z = depth.Load(int3(xy, 0));
    float2 measured = vectors.Load(int3(xy, 0));
    [branch] if (reprojectWater) {
        float4 mask = material.Load(int3(xy, 0));
        float3 encoded = mask.rgb / max(mask.a, .02);
        if (mask.a >= .02 && waterMaterial(encoded)) {
            float3 ray = eyeRay(pos.xy, renderSize, jitter, water);
            float z = waterZ(ray, encoded, water);
            if (z > 0) {
                // Reflectors sit over the sky or seabed and have no mesh
                // velocity of their own. Reproject the world-space waves.
                o.z = rcp(max(z, 1.));
                o.velocity = history ? cameraMotion(pos.xy, o.z) : 0;
                return o;
            }
        }
    }
#endif
    float2 camera = cameraMotion(pos.xy, o.z);
    bool matched = o.z > 0 && all(abs(measured) < renderSize);
    o.velocity = history ? (matched ? measured : camera) : 0;
    return o;
}
#else
Texture2D<float> depth : register(t0);
Texture2D<float2> vectors : register(t1);
// Warm foreground, cool background. Use the same transfer function for
// the on-screen key and the depth image.
float3 heat(float t) {
    float3 c = lerp(float3(1, 1, .84), float3(1, .77, .24), saturate(t * 4));
    c = lerp(c, float3(1, .32, .24), saturate((t - .25) * 6));
    c = lerp(c, float3(.67, .21, .62), saturate((t - 5./12) * 6));
    c = lerp(c, float3(.19, .32, .78), saturate((t - 7./12) * 6));
    return lerp(c, float3(.04, .07, .20), saturate((t - .75) * 4));
}
float4 ps_main(float4 pos : SV_Position) : SV_Target {
    bool inspector = mode == 2;
    float2 key = pos.xy - float2(margin, margin + panelHeight);
    if (inspector && all(key >= 0) && key.x < panelWidth && key.y < margin * .5)
        return float4(heat(key.x / max(panelWidth, 1u)), 1);
    int2 xy = int2(pos.xy * renderSize / outputSize);
    float z = depth.Load(int3(xy, 0));
    if (mode >= 3) {
        float2 v = vectors.Load(int3(xy, 0));
        if (mode == 4 && history)
            v -= cameraMotion(xy + .5, z);
        float speed = length(v);
        float intensity = saturate(log2(1 + max(0, speed - .08)) * .32);
        float2 dir = v / max(speed, .001);
        return float4(intensity * (.55 + .45 * float3(dir.x, dir.y, -dir.x)), 1);
    }
    if (z <= 0) return float4(0, 0, 0, 1);
    // Fixed logarithmic scale in game units, so brightness stays stable
    // during turns. Reserve black for pixels without a depth write.
    float t = saturate((-log2(z) - 5) / 12);
    float3 c = inspector ? heat(t) : 1 - 0.93 * t;
    return float4(c, 1);
}
#endif
