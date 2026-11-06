#include "../ShaderSurface.hlsli"
#include "WindCommon.hlsli"
float4 main(VertexShaderOutput input) : SV_TARGET {
    float4 color = gGraphTextures[0].Sample(gSampler, input.texcoord) * Tint;
    clip(color.a - Cutoff);
    return EvaluateSurface(input, color, normalize(input.normal), 0, .7, true, kLightingModePBR, 1);
}
