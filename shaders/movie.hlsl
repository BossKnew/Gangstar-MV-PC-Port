// The checked movie's nclc metadata specifies BT.709. NV12 is uploaded
// losslessly as R8 rows: Y followed by interleaved half-resolution UV.
Texture2D<float> planes : register(t0);
float4 vs_main(uint id : SV_VertexID) : SV_Position {
    return float4(id == 1 ? 3 : -1, id == 2 ? -3 : 1, 0, 1);
}
float4 ps_main(float4 position : SV_Position) : SV_Target {
    int2 xy = int2(position.xy);
    int2 uv = int2(xy.x & ~1, 720 + xy.y / 2);
    float y = (255 * planes.Load(int3(xy,0)) - 16) / 219;
    float u = (255 * planes.Load(int3(uv,0)) - 128) / 224;
    float v = (255 * planes.Load(int3(uv + int2(1,0),0)) - 128) / 224;
    return float4(y + 1.5748*v, y - .187324*u - .468124*v, y + 1.8556*u, 1);
}
