#include "../ShaderSurface.hlsli"
#include "../ShaderGraphCommon.hlsli"
// Builder declaration order: each parameter occupies c0, c1, ... (16 bytes).
cbuffer Parameters : register(b3) {
    float4 Tint : packoffset(c0);
    float Speed : packoffset(c1);
}
float4 main(VertexShaderOutput input) : SV_TARGET {
    float4 color = gGraphTextures[0].Sample(gSampler, input.texcoord) * Tint;
    color.rgb *= .55 + .45 * sin(gGraphTime * Speed);
    return color;
}
