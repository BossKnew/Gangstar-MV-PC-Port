// Decode the legacy sRGB image through its SRV. The upscaler operates
// on linear light. Encode once before the original display-space HUD.
Texture2D<float4> source : register(t0);
SamplerState linearClamp : register(s0);
cbuffer Transfer : register(b0) {
    float2 pixelSize;
    uint encode;
};
float4 ps_main(float4 pos : SV_Position) : SV_Target {
    float4 color = source.SampleLevel(linearClamp, pos.xy * pixelSize, 0);
    if (!encode) return color;
    float3 c = saturate(color.rgb);
    float3 high = 1.055 * pow(c, 1.0 / 2.4) - .055;
    return float4(lerp(12.92 * c, high, step(.0031308, c)), 1);
}
