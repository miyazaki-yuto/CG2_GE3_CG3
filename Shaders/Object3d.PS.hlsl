#include "ShaderSurface.hlsli"
float4 main(VertexShaderOutput input) : SV_TARGET {
    float2 uv = mul(float4(input.texcoord,0,1),gUVTransform).xy;
    float4 baseColor = gTexture.Sample(gSampler,uv)*gMaterialColor;
    float metallic=saturate(gMaterialMetallic), roughness=clamp(gMaterialRoughness,0.04f,1.0f);
    if(gMetallicRoughnessMapEnabled!=0){float4 mr=gMetallicRoughnessTexture.Sample(gSampler,uv);metallic*=saturate(mr.b);roughness=clamp(roughness*saturate(mr.g),0.04f,1.0f);}
    return EvaluateSurface(input,baseColor,ApplyNormalMap(input.normal,input.tangent,uv),metallic,roughness,gEnableLighting!=0,gLightingMode,1);
}
