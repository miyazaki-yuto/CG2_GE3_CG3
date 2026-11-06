#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter3;
    float4 gParameter6;
    float4 gParameter11;
    float4 gParameter12;
    float4 gParameter13;
    float4 gParameter14;
}
static const float gGraphCutoff = 0.500000;
struct TransformationMatrix { float4x4 WVP; float4x4 World; float4x4 WorldInverseTranspose; };
cbuffer Transform:register(b1){TransformationMatrix graphTransform;}
VertexShaderOutput main(VertexShaderInput vertex){
    float4 skinnedPosition=SkinPosition(vertex.position,vertex.boneIndices,vertex.boneWeights);
    float3 graphObjectPosition=skinnedPosition.xyz;
    float3 graphObjectNormal=SkinDirection(vertex.normal,vertex.boneIndices,vertex.boneWeights);
    float3 graphTangent=SkinDirection(vertex.tangent.xyz,vertex.boneIndices,vertex.boneWeights);
    VertexShaderOutput input=(VertexShaderOutput)0; input.texcoord=vertex.texcoord; input.worldPosition=mul(skinnedPosition,graphTransform.World).xyz; input.normal=GraphSafeNormal(mul(graphObjectNormal,(float3x3)graphTransform.WorldInverseTranspose)); input.tangent=float4(GraphSafeNormal(mul(graphTangent,(float3x3)graphTransform.World)),vertex.tangent.w);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
    skinnedPosition.xyz += float3(0,0,0);
    graphObjectNormal = GraphSafeNormal(graphObjectNormal);
    VertexShaderOutput output=input;output.position=mul(skinnedPosition,graphTransform.WVP);output.worldPosition=mul(skinnedPosition,graphTransform.World).xyz;output.objectPosition=skinnedPosition.xyz;output.normal=GraphSafeNormal(mul(graphObjectNormal,(float3x3)graphTransform.WorldInverseTranspose));return output;
}
