#include "../Object3d.hlsli"
#include "WindCommon.hlsli"
SamplerState gSampler : register(s0);
float4 main(VertexShaderOutput input) : SV_TARGET {
    clip(gGraphTextures[0].Sample(gSampler, input.texcoord).a * Tint.a - Cutoff);
    return 0;
}
