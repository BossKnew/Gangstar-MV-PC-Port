// Screen-space reflections on the original game's visible vehicle and sea
// fragments. All textures are single-sampled, in internal render pixels.
#include "water.hlsli"
Texture2D<float4> scene : register(t0);
Texture2D<float> depth : register(t1);       // 1 / eye Z, zero for sky
Texture2D<float4> material : register(t2);  // premultiplied surface data + coverage
Texture2D<float4> ocean : register(t3);
SamplerState linearClamp : register(s0);
SamplerState linearWrap : register(s1);
cbuffer Camera : register(b0) {
    float2 size;
    float2 jitter;
    WaterView view;
    uint upscale;
    float daylight;
    float4 seaUV; // mirrored rotation/scale, translation
};

float2 project(float3 p) {
    return (.5 + float2(.5, -.5) * view.focal * p.xy / p.z) * size + jitter;
}
float3 readColor(float2 uv) {
    return scene.SampleLevel(linearClamp, uv, 0).rgb;
}
float3 softColor(float2 uv, float radius) {
    float2 px = radius / size;
    return .4 * readColor(uv) + .15 * (readColor(uv + float2(px.x, 0)) +
        readColor(uv - float2(px.x, 0)) + readColor(uv + float2(0, px.y)) +
        readColor(uv - float2(0, px.y)));
}
float interior(float2 uv) {
    float2 edge = min(uv, 1 - uv);
    return smoothstep(0, .065, min(edge.x, edge.y));
}

// Trace in projected space. Reciprocal eye Z is linear along this line;
// interpolating eye Z directly would slide the hit as the camera turns.
float3 trace(float3 origin, float3 dir, bool sea) {
    // The skyline can be nearly 900 m away in eye Z. An oblique ray
    // travels farther than this, especially near the sides of a wide view.
    float lengthLimit = sea ? 180000. : 42000.;
    if (dir.z < 0) lengthLimit = min(lengthLimit, (origin.z - 2.) / -dir.z);
    if (lengthLimit < 3.) return 0;
    float3 end = origin + lengthLimit * dir;
    float3 a = float3(project(origin), rcp(origin.z));
    float3 delta = float3(project(end), rcp(end.z)) - a;
    float2 bound = lerp(float2(1, 1), size - 1, step(0, delta.xy));
    float2 edge = abs(bound - a.xy) / max(abs(delta.xy), .0001);
    delta *= min(1., min(edge.x, edge.y));
    float pixels = max(abs(delta.x), abs(delta.y));
    if (pixels < 2.) return 0;
    int steps = min(48, int(ceil(pixels)));
    float lo = 0, hi = 0;
    [loop] for (int i = 1; i <= steps; ++i) {
        float f = float(i) / steps;
        float t = f * (.28 + .72 * f);
        float3 p = a + t * delta;
        if (any(p.xy < 0) || any(p.xy >= size) || p.z <= 0) break;
        float d = depth.Load(int3(p.xy, 0));
        // Ignore the near surface and the originating paint. Select the
        // first crossing, then refine just that interval outside the march.
        if (t * pixels >= 1.5 && d >= p.z &&
            (sea || material.Load(int3(p.xy, 0)).a <= .25)) {
            hi = t;
            break;
        }
        lo = t;
    }
    if (hi == 0) return 0;
    [unroll] for (int j = 0; j < 7; ++j) {
        float mid = (lo + hi) * .5;
        float3 m = a + mid * delta;
        float sampleZ = depth.Load(int3(m.xy, 0));
        if (sampleZ >= m.z && (sea || material.Load(int3(m.xy, 0)).a <= .25))
            hi = mid;
        else
            lo = mid;
    }
    float3 p = a + hi * delta;
    float hit = depth.Load(int3(p.xy, 0));
    if (hit <= 0) return 0;
    float z = rcp(p.z);
    // Measure the excess at the near end of the final bracket. Using
    // the far end rejects valid hits on distant walls at grazing angles.
    float gap = max(0., rcp(a.z + lo * delta.z) - rcp(hit));
    float thickness = (sea ? 55. : 16.) + .015 * z;
    if (gap > thickness) return 0;
    float travel = abs(z - origin.z) + length(p.xy - a.xy) * z / (size.y * view.focal.y);
    if (travel < (sea ? 16. : 7.)) return 0;
    float2 uv = p.xy / size;
    float weight = interior(uv) * (1 - smoothstep(.4, 1., gap / thickness));
    return float3(uv, weight);
}

// A pixel covers a long strip of sea near the horizon. Integrate each
// wave over that footprint before reflecting, so subpixel ripples cannot
// throw a ray across the skyline as the projection jitters.
float wave(float2 xy, float2 dx, float2 dy, float2 frequency, float speed) {
    float2 gradient = float2(dot(dx, frequency), dot(dy, frequency));
    float attenuation = exp2(-.18 * dot(gradient, gradient));
    return attenuation * cos(dot(xy, frequency) + speed * view.time);
}
float3 waterNormal(float3 eyePosition) {
    // Anchor wave phases to world metres instead of the camera or screen.
    float4 east = view.east, north = view.north, up = view.up;
    float2 offset = float2(dot(eyePosition, east.xyz), dot(eyePosition, north.xyz));
    float2 xy = .01 * (float2(east.w, north.w) + offset);
    float dist = .01 * eyePosition.z;
    // Differentiate ray * (-height / dot(ray, up)) analytically. Screen
    // derivatives inside the material branch are undefined at shorelines.
    float2 scale = upscale ? float2(2, -2) * dist / (size * view.focal) : 0;
    float2 dx = scale.x * (float2(east.x, north.x) + up.x * offset / up.w);
    float2 dy = scale.y * (float2(east.y, north.y) + up.y * offset / up.w);
    float fine = 1 - smoothstep(25., 130., dist);
    float2 slope = float2(.012, .006) * wave(xy, dx, dy, float2(1.7, .85), 1.36)
                 + float2(-.006, .013) * wave(xy, dx, dy, float2(-1.1, 2.5), -1.83)
                 + fine * (float2(.009, -.005) * wave(xy, dx, dy, float2(5.8, -3.2), 2.41)
                         + float2(.003, .006) * wave(xy, dx, dy, float2(4.6, 9.2), -3.07));
    slope *= .78 * (1 - smoothstep(90., 480., dist));
    return normalize(up.xyz + slope.x * east.xyz + slope.y * north.xyz);
}

float4 ps_main(float4 pos : SV_Position) : SV_Target {
    int3 coord = int3(pos.xy, 0);
    float4 base = scene.Load(coord);
    float4 mask = material.Load(coord);
    if (mask.a < .02) return base;
    float3 encoded = mask.rgb / mask.a;
    bool sea = waterMaterial(encoded);
    float3 ray = eyeRay(pos.xy, size, jitter, view);
    float3 n, p;
    if (sea) {
        float z = waterZ(ray, encoded, view);
        if (z <= 0) return base;
        p = ray * z;
        n = waterNormal(p);
    } else {
        float d = depth.Load(coord);
        if (d <= 0) return base;
        p = ray / d;
        n = encoded * 2 - 1;
        if (dot(n, n) < .1) return base;
        n = normalize(n);
    }
    float3 incident = normalize(ray);
    if (dot(n, incident) > 0) n = -n;
    float facing = saturate(dot(-incident, n));
    float3 reflected = reflect(incident, n);
    float3 hit = trace(p + n * max(1., p.z * .00035) + reflected * 2., reflected, sea);
    float fresnel = pow(1 - facing, 5.);
    float3 radiance;
    float strength;
    if (sea) {
        // The uncovered background contains the lower sky gradient. It is
        // only a visibility mask, never the water's diffuse colour. Sample
        // the same world-anchored material on both sides of a sector edge.
        bool gap = encoded.b > .06;
        bool tiled = any(seaUV.xy != 0);
        if (gap || (tiled && view.seaCoverage != 0)) {
            float2 xy = float2(view.east.w, view.north.w) +
                        float2(dot(p, view.east.xyz), dot(p, view.north.xyz));
            float2 uv = float2(dot(xy, seaUV.xy), dot(xy, float2(seaUV.y, -seaUV.x))) + seaUV.zw;
            float3 water = float3(.30, .48, .62);
            if (tiled) {
                float3 detail = ocean.SampleLevel(linearWrap, uv, 0).rgb;
                // The original map has no mip chain. Fade unresolved texels.
                water = lerp(water, detail, .88 * (1 - smoothstep(3500., 18000., p.z)));
            }
            water *= lerp(float3(.29, .37, .52), float3(.85, .94, 1), daylight);
            // Retain local shallows and foam without reintroducing a jump
            // when the underlying mesh vanishes. Respect alpha occluders.
            if (!gap) water += clamp(base.rgb - water, -.20, .20) * .22;
            base.rgb = lerp(base.rgb, water, mask.a * (1 - smoothstep(95000., 130000., p.z)));
        }
        // Project the sky direction for misses. Near a screen edge, fade
        // to the local water tint instead of stretching the last texel.
        float2 skyUV = project(float3(reflected.xy, max(.01, reflected.z))) / size;
        float sky = 0;
        if (reflected.z > 0 && all(skyUV > 0) && all(skyUV < 1)) {
            float background = depth.Load(int3(skyUV * size, 0));
            sky = interior(skyUV) * (1 - smoothstep(1. / 83000., 1. / 63000., background));
        }
        float3 fallback = lerp(base.rgb, softColor(saturate(skyUV), 2.), sky * .66);
        radiance = lerp(fallback, softColor(hit.xy, .95), hit.z);
        strength = (.10 + .69 * fresnel) * (1 - smoothstep(65000., 130000., p.z));
    } else {
        // Preserve the original environment map on misses. A broad,
        // direction-dependent lobe softens the transition to screen hits.
        float2 sphere = .5 + float2(.43, -.43) * reflected.xy / sqrt(max(.5, 1.5 + reflected.z));
        float3 fallback = lerp(base.rgb, softColor(sphere, max(3., size.y * .018)), .40);
        radiance = lerp(fallback, softColor(hit.xy, 1.3), hit.z);
        strength = (.25 + .49 * fresnel) * (1 - smoothstep(7500., 21000., p.z));
    }
    return float4(lerp(base.rgb, radiance, strength * mask.a), base.a);
}
