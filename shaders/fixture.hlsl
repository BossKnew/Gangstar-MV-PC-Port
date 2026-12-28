struct Input { float3 pos : POSITION; float2 uv : TEXCOORD; float4 color : COLOR; };
struct Output { float4 pos : SV_POSITION; float2 uv : TEXCOORD; float4 color : COLOR; };

Output vs_main(Input vertex) {
    Output o;
    o.pos = float4(vertex.pos, 1.0);
    o.uv = vertex.uv;
    o.color = vertex.color;
    return o;
}

Texture2D<float4> image : register(t0);
SamplerState nearest : register(s0);

float4 ps_main(Output input) : SV_TARGET {
    return image.Sample(nearest, input.uv) * input.color;
}
