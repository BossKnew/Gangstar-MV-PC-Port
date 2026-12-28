# SMAA

Source files from [iryoku/smaa](https://github.com/iryoku/smaa), with the [upstream license](SMAA-LICENSE.txt).

| Upstream path | Original Git blob |
| --- | --- |
| SMAA.hlsl | `2c8d4979edb78d7ca9a8c251e01ae6518f48789f` |
| Textures/AreaTex.h | `6c8a00b65cf797083b50407646c5a2598c827bc6` |
| Textures/SearchTex.h | `9a65bba90d378d3d4bc43a746d142935c8f28fb0` |
| LICENSE.txt | `dbce0e6bc8574fd9c8e3eb0500b04243bc1a42d6` |

In SMAA.hlsl the two HLSL 4 sampler declarations use explicit s0 and s1 registers.
The [D3D12 root signature](../../src/d3d12/smaa.cpp) supplies their original filtering and clamp settings.
The [shader entry points](../../shaders/smaa_1x.hlsl) select the Ultra preset, color edge detection and zero subsample indices for SMAA 1x.
