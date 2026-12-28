#include "actor_fade.hlsli"
// The D3D12 SRV supplies the legacy swizzle for alpha-only textures.
Texture2D<float4> image : register(t0);
SamplerState filterState : register(s0);
#ifdef PAINT
Texture2D<float4> environmentMap : register(t1);
SamplerState environmentSampler : register(s1);
#endif
cbuffer DrawConstants : register(b0) {
    uint comparison;
    float reference;
    float2 jitter;
    float2 halfSize; // (width/2, -height/2)
    uint blendMode;
    uint surface;
    uint light; // 1 static sector, 2 lamp, 3 celestial billboard
    float night;
    float opacity;
    uint skyline;
    float2 textureSize; // zero for point sampling
};
struct Interpolants {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD;
    float4 color : COLOR;
    float viewZ : TEXCOORD1;
#if defined(SCENE) && !defined(NATIVE_DEPTH)
    float3 previous : TEXCOORD2;
#endif
#ifdef PAINT
    float3 normal : TEXCOORD3;
    float2 glossUV : TEXCOORD4;
#endif
};
Interpolants vs_main(float4 clip : POSITION, float2 uv : TEXCOORD, float4 color : COLOR
#if defined(SCENE) && !defined(NATIVE_DEPTH)
                     , float3 previous : PREVIOUS
#endif
#ifdef PAINT
                     , float4 normal : NORMAL, float2 glossUV : TEXCOORD1
#endif
) {
    Interpolants o;
    o.position = clip;
#if defined(SCENE) && !defined(NATIVE_DEPTH)
    o.position.xy += jitter / halfSize * clip.w;
    o.previous = previous;
#endif
    o.uv = uv;
#ifdef PAINT
    o.normal = normal.xyz * 2 - 1;
    o.glossUV = glossUV;
#endif
    o.color = color;
    o.viewZ = clip.w;
    return o;
}
float4 celestial(float2 p, float4 tint) {
    float r = length(p);
    float aa = max(fwidth(r) * .62, .014);
    float disc = 1 - smoothstep(1 - aa, 1 + aa, r);
    float glow = exp2(-1.65 * abs(r - .94)) * .56 + exp2(-.135 * r * r) * .32;
    float3 core, rim;
    if (tint.r > .5) {
        // Warmer at the horizon, pale gold at altitude.
        core = lerp(float3(1, .82, .48), float3(1, 1, .96), tint.g);
        rim = lerp(float3(1, .40, .12), float3(1, .87, .48), tint.g);
    } else {
        // Soft maria and a modest limb falloff, fixed in disc space.
        float2 a = (p - float2(-.32, .28)) * float2(2.9, 2.2);
        float2 b = (p - float2(.26, .10)) * float2(2.5, 3.2);
        float2 c = (p - float2(.48, -.31)) * float2(4.8, 5.5);
        float maria = 1 - smoothstep(.35, 1.22, min(length(a), min(length(b), length(c))) +
                                                .11 * sin(19 * p.x + 9 * p.y) * cos(13 * p.y));
        core = float3(.92, .95, 1) * (1 - .18 * maria - .13 * saturate(r * r));
        rim = float3(.56, .71, 1);
        glow *= .48;
    }
    return float4(lerp(rim, core, disc), tint.a * lerp(glow, 1, disc));
}

float3 litWindows(float2 uv, float3 texel, float3 base) {
    // Warm panes embedded in dark, cool walls. Sample in texture space
    // so the mask stays on the building as the camera moves.
    float warm = smoothstep(.044, .13, texel.r - texel.b) *
                 smoothstep(.24, .53, texel.g) * smoothstep(.51, .74, texel.g / max(.01, texel.r));
    [branch] if (warm > 0) {
        uint w, h;
        image.GetDimensions(w, h);
        float2 t = 12.0 / float2(w, h);
        float3 wall = (image.SampleLevel(filterState, uv + float2(t.x, 0), 0).rgb +
                       image.SampleLevel(filterState, uv - float2(t.x, 0), 0).rgb +
                       image.SampleLevel(filterState, uv + float2(0, t.y), 0).rgb +
                       image.SampleLevel(filterState, uv - float2(0, t.y), 0).rgb) * .25;
        float contrast = smoothstep(.04, .24, texel.r - wall.r);
        float cool = smoothstep(-.075, .025, wall.b - wall.r);
        float pane = warm * contrast * cool * (1 - smoothstep(.39, .65, wall.g));
        base += float3(1, .75, .38) * night * pane * (.27 + .37 * texel.r) * (1 - .55 * base);
    }
    return base;
}

float4 sampleBase(float2 uv) {
#ifdef REACTIVE
    // Most city atlases have only level zero. Integrate over an input
    // pixel when minifying, keeping the original sampler for close-ups.
    float2 dx = ddx(uv), dy = ddy(uv);
    float2 tx = dx * textureSize, ty = dy * textureSize;
    float span2 = max(dot(tx, tx), dot(ty, ty));
    [branch] if (span2 > 1) {
        // Rotated four-sample grid. Fade in from a single tap at 1:1.
        float radius = .125 * (1 - rcp(span2));
        float2 a = (3 * dx + dy) * radius, b = (3 * dy - dx) * radius;
        return .25 * (image.SampleGrad(filterState, uv + a, dx, dy) +
                      image.SampleGrad(filterState, uv - a, dx, dy) +
                      image.SampleGrad(filterState, uv + b, dx, dy) +
                      image.SampleGrad(filterState, uv - b, dx, dy));
    }
    return image.SampleGrad(filterState, uv, dx, dy);
#else
    return image.Sample(filterState, uv);
#endif
}

float4 shade(Interpolants frag) {
    actorCoverage(frag.position.xy, opacity);
    [branch] if (light == 3) return celestial(frag.uv, frag.color);
    float4 texel = sampleBase(frag.uv);
    float4 color = frag.color * texel;
    [branch] if (light == 1) color.rgb = litWindows(frag.uv, texel.rgb, color.rgb);
    if (light == 2) color.rgb *= 1 + night * float3(1.05, .94, .80);
#ifdef PAINT
    // Original unit 1 combiner. Keep this layer even without a scene camera.
    float4 env = environmentMap.Sample(environmentSampler, frag.glossUV);
    color = float4(saturate(color.rgb + env.rgb), color.a * env.a);
#endif
    // OpenGL compare order, 0 disabled, 1 NEVER ... 8 ALWAYS.
    bool pass = comparison == 0 || comparison == 8 ||
                (comparison == 2 && color.a < reference) ||
                (comparison == 3 && color.a == reference) ||
                (comparison == 4 && color.a <= reference) ||
                (comparison == 5 && color.a > reference) ||
                (comparison == 6 && color.a != reference) ||
                (comparison == 7 && color.a >= reference);
    if (!pass) discard;
    return color;
}
#ifndef SCENE
float4 ps_main(Interpolants frag) : SV_Target {
    return shade(frag);
}

#else
struct SceneOutput {
    float4 color : SV_Target0;
    float depth : SV_Target1;
#ifndef NATIVE_DEPTH
    float2 velocity : SV_Target2;
#endif
#ifdef REACTIVE
    float reactive : SV_Target3;
#endif
#ifdef REFLECTIONS
#ifdef REACTIVE
    float4 material : SV_Target4;
#elif defined(NATIVE_DEPTH)
    float4 material : SV_Target2;
#else
    float4 material : SV_Target3;
#endif
#endif
};
SceneOutput ps_main(Interpolants frag) {
    SceneOutput o;
    o.color = shade(frag);
#ifdef REACTIVE
    // Alpha-blended effects have no independent velocity. Estimate the
    // contribution of additive and multiplicative draws from their RGB.
    float amount = o.color.a;
    if (blendMode == 1) amount = 0;
    if (blendMode == 3) amount = max(o.color.r, max(o.color.g, o.color.b));
    if (blendMode == 5) amount = 1 - min(o.color.r, min(o.color.g, o.color.b));
    // The distant skyline is a static alpha-blended panorama over the
    // sky shell. Its opacity is not an estimate of temporal change.
    if (skyline) amount *= .05;
    o.reactive = opacity < 1 ? 1 : .8 * saturate(amount);
#ifdef REFLECTIONS
    if (surface == 1) o.reactive = max(o.reactive, .3);
    // Keep some response to animated ripples without rejecting the
    // camera-reprojected water on every jitter phase.
    if (surface == 2) o.reactive = .08;
#endif
#endif
#ifdef REFLECTIONS
    // Depth testing, alpha discard and later opaque draws all participate
    // in visibility. Black RGB + coverage is water, encoded normals are paint.
#ifdef PAINT
    float3 n = frag.normal * rsqrt(max(dot(frag.normal, frag.normal), 1.e-8));
    o.material = float4(.5 + .5 * n, 1);
#else
    // For ordinary translucent occluders alpha only attenuates existing coverage.
    // Reserve a value inside the water range, distinct from both a cleared
    // mask and a unit paint normal. Opaque foreground overwrites it normally.
    o.material = float4(0, 0, surface == 4 ? .125 : 0,
                        surface == 2 || surface == 4 ? 1 : (surface == 3 ? o.color.a : 0));
#endif
#endif
    // Explicit perspective-correct interpolation preserves eye Z through
    // clipping, independent of the rasterizer's viewport depth interval.
    o.depth = rcp(max(frag.viewZ, 1.0));
#ifndef NATIVE_DEPTH
    // Current -> previous, unjittered render pixels, +Y down. Previous
    // clip coordinates interpolate with the current perspective weights.
    float2 current = frag.position.xy - jitter - abs(halfSize);
    o.velocity = frag.previous.z > 0.001
        ? clamp(frag.previous.xy / frag.previous.z * halfSize - current, -60000., 60000.)
        : float2(65504, 65504);
#endif
    return o;
}
#endif
