// Scene-only processing at the internal resolution, before AA, SR and HUD.
Texture2D<float4> source : register(t0);
Texture2D<float> depth : register(t1); // 1 / view Z in centimetres
Texture2D<float4> detail : register(t2);
SamplerState linearClamp : register(s0);
cbuffer Post : register(b0) {
    float2 fullSize;
    float2 jitter;
    float2 focal;
    float2 dstSize;
};

// An SSAO texel stores the amount of light blocked and the distance to
// the surface (metres). Zero distance denotes an ignored or empty sample.
static const float radius = .82;
static const float range = 65.;
float3 eye(int2 pixel) {
    float d = depth.Load(int3(pixel, 0));
    float2 ray = ((pixel + .5 - jitter) / fullSize * 2 - 1) * float2(1, -1) / focal;
    return float3(ray, 1) * (.01 / max(d, 1.e-7));
}
float3 tangent(int2 px, int2 axis, float3 p) {
    float3 left = p - eye(px - axis);
    float3 right = eye(px + axis) - p;
    return abs(left.z) < abs(right.z) ? left : right;
}
float2 occlusion(float4 pos : SV_Position) : SV_Target {
    int2 pixel = 2 * int2(pos.xy);
    float3 p = eye(pixel);
    if (p.z >= range) return 0;
    float3 n = cross(tangent(pixel, int2(1, 0), p), tangent(pixel, int2(0, 1), p));
    float len2 = dot(n, n);
    if (len2 < 1.e-18) return float2(0, p.z);
    n *= (dot(n, p) > 0 ? -1 : 1) * rsqrt(len2);

    // Sample eight sectors at three distances. A stationary, interleaved
    // rotation keeps the kernels decorrelated without frame-to-frame noise.
    float extent = min(fullSize.y * .14, radius * .5 * focal.y * fullSize.y / p.z);
    uint2 tile = uint2(pos.xy) & 3;
    float angle = ((tile.x * 5 + tile.y * 3) & 15) * .049087385;
    float2 axis;
    sincos(angle, axis.y, axis.x);
    float blocked = 0;
    [unroll] for (int sector = 0; sector < 8; ++sector) {
        float horizon = 0;
        [unroll] for (int ring = 0; ring < 3; ++ring) {
            float scale = ring == 0 ? .11 : (ring == 1 ? .36 : .76);
            float distancePx = max(1.25, scale * extent * ((sector & 1) ? 1.12 : .88));
            int2 q = pixel + int2(round(axis * distancePx));
            float3 offset = eye(q) - p;
            float r2 = dot(offset, offset);
            float angular = saturate((dot(offset, n) - .009) * rsqrt(max(r2, .00001)) - .065);
            horizon = max(horizon, angular * saturate(1 - r2 / (radius * radius)));
        }
        blocked += horizon;
        axis = float2(axis.x - axis.y, axis.x + axis.y) * .70710678;
    }
    float fade = smoothstep(2, 6, extent) * (1 - smoothstep(35., range, p.z));
    return float2(min(.55, blocked * .185) * fade, p.z);
}
float depthWeight(float z, float sampleZ) {
    float error = (z - sampleZ) / (.025 + .018 * z);
    return rcp(1 + error * error);
}
float2 denoise(float4 pos : SV_Position) : SV_Target {
    int2 px = int2(pos.xy);
    float2 center = source.Load(int3(px, 0)).rg;
    if (!center.y) return 0;
    float sum = 0, total = 0;
    [unroll] for (int y = -2; y <= 2; ++y) {
        [unroll] for (int x = -2; x <= 2; ++x) {
            float2 tap = source.Load(int3(px + int2(x, y), 0)).rg;
            float spatial = exp2(-.45 * (x*x + y*y));
            float w = tap.y > 0 ? spatial * depthWeight(center.y, tap.y) : 0;
            sum += w * tap.x;
            total += w;
        }
    }
    return float2(sum / max(total, 1.e-5), center.y);
}
float4 shade(float4 pos : SV_Position) : SV_Target {
    int2 px = int2(pos.xy);
    float4 base = source.Load(int3(px, 0));
    float z = .01 / max(depth.Load(int3(px, 0)), 1.e-7);
    if (z >= range) return base;
    // Joint bilateral upsampling. If a thin object has no representative
    // at half resolution, leave its color intact instead of importing a halo.
    float2 f = frac(.5 * px);
    float dark = 0, weight = 0;
    [unroll] for (int i = 0; i < 4; ++i) {
        int2 d = int2(i & 1, i >> 1);
        float2 sampleAO = detail.Load(int3(px / 2 + d, 0)).rg;
        float2 tent = 1 - abs(f - d);
        float w = sampleAO.y > 0 ? tent.x * tent.y * depthWeight(z, sampleAO.y) : 0;
        dark += sampleAO.x * w;
        weight += w;
    }
    base.rgb *= 1 - dark / max(.22, weight);
    return base;
}

// Bright-pass on the game's display-referred UNORM color. Separate the
// near scene from the sky/backdrop to keep the entire horizon from glowing.
float3 bright(int2 pixel) {
    pixel = min(pixel, int2(fullSize) - 1);
    float3 c = source.Load(int3(pixel, 0)).rgb;
    float d = depth.Load(int3(pixel, 0));
    float luma = dot(c, float3(.2126, .7152, .0722));
    float peak = max(c.r, max(c.g, c.b));
    float nearScene = smoothstep(1. / 82000., 1. / 52000., d);
    float energy = lerp(luma, peak, .52);
    float gate = lerp(.935, .78, nearScene);
    float intensity = smoothstep(gate - .08, 1., energy) * saturate((energy - gate + .08) / (1.08 - gate));
    return c * c * intensity * lerp(.28, 1., nearScene);
}
float3 highlights(float4 pos : SV_Position) : SV_Target {
    int2 p = int2(pos.xy) * 2;
    return .25 * (bright(p) + bright(p + int2(1,0)) + bright(p + int2(0,1)) + bright(p + 1));
}
float3 color(float2 uv) {
    return source.SampleLevel(linearClamp, uv, 0).rgb;
}
float3 reduce(float4 pos : SV_Position) : SV_Target {
    float2 uv = pos.xy / dstSize;
    float2 d = .5 / dstSize;
    return .5 * color(uv) + .125 * (color(uv + d) + color(uv - d) +
        color(uv + float2(d.x, -d.y)) + color(uv + float2(-d.x, d.y)));
}
float3 halo(float2 uv, float2 r) {
    float3 sum = color(uv + float2(2*r.x, 0)) + color(uv - float2(2*r.x, 0))
               + color(uv + float2(0, 2*r.y)) + color(uv - float2(0, 2*r.y));
    [unroll] for (int i = 0; i < 4; ++i) {
        float2 d = float2((i & 1) ? r.x : -r.x, (i & 2) ? r.y : -r.y);
        sum += 2 * color(uv + d);
    }
    return sum / 12.;
}
float3 expand(float4 pos : SV_Position) : SV_Target {
    // Add this wide lobe into the next finer level, retaining local detail.
    return .74 * halo(pos.xy / dstSize, 1.25 / dstSize);
}
float4 combine(float4 pos : SV_Position) : SV_Target {
    float4 base = detail.Load(int3(pos.xy, 0));
    float3 glow = halo(pos.xy / dstSize, 1.25 / dstSize);
    base.rgb += (1 - base.rgb) * (1 - exp2(-.47 * glow));
    return base;
}
