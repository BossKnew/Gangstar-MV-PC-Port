// Shared by the reflection pass and the single-sample temporal resolve.
// The raw depth buffer still sees through the translucent sea.
struct WaterView {
    float2 focal;
    float time;
    float seaCoverage; // 0 no gap filling, 1 original map, 2 extended ocean
    // Columns of world-to-eye rotation, with the camera position in w.
    float4 east, north, up;
};

float3 eyeRay(float2 pixel, float2 size, float2 jitter, WaterView view) {
    return float3(((pixel - jitter) / size * 2 - 1) * float2(1, -1) / view.focal, 1);
}

bool waterMaterial(float3 encoded) {
    return dot(encoded, encoded) < .04;
}

float waterZ(float3 ray, float3 encoded, WaterView view) {
    float vertical = dot(ray, view.up.xyz);
    if (vertical >= -.0001 || view.up.w <= 0) return 0;
    float z = -view.up.w / vertical;
    if (z >= 130000.) return 0;
    if (encoded.b > .06) {
        // Only exposed sky can fill a missing water triangle.
        if (view.seaCoverage == 0) return 0;
        float3 p = ray * z;
        float2 xy = float2(view.east.w, view.north.w) +
                    float2(dot(p, view.east.xyz), dot(p, view.north.xyz));
        if (view.seaCoverage == 1 && (any(xy < float2(-120719, -110358)) ||
                                     any(xy > float2(119609, 146129)))) return 0;
    }
    return z;
}
