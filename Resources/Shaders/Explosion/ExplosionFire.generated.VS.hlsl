#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter2;
    float4 gParameter3;
    float4 gParameter4;
    float4 gParameter6;
    float4 gParameter7;
    float4 gParameter8;
}
static const float gGraphCutoff = 0.500000;
#include "../Includes/Explosion.hlsli"
#line 1 "ShaderGraphNode_12"
float GraphCustom12(float3 P,float Seed,float Age){
return ExplosionBillow(P, Seed, Age);
}
#line 1 "ShaderGraphNode_13"
float3 GraphCustom13(float3 P,float Billow,float Seed,float Age,float Displace){
float detail = ExplosionNoise3(P * 6.0 + Seed * 3.1 + Age * 0.8);
return normalize(P) * (Billow * 0.85 + detail * 0.15 - 0.35) * Displace;
}
struct TransformationMatrix { float4x4 WVP; float4x4 World; float4x4 WorldInverseTranspose; };
cbuffer Transform:register(b1){TransformationMatrix graphTransform;}
VertexShaderOutput main(VertexShaderInput vertex){
    float4 skinnedPosition=SkinPosition(vertex.position,vertex.boneIndices,vertex.boneWeights);
    float3 graphObjectPosition=skinnedPosition.xyz;
    float3 graphObjectNormal=SkinDirection(vertex.normal,vertex.boneIndices,vertex.boneWeights);
    float3 graphTangent=SkinDirection(vertex.tangent.xyz,vertex.boneIndices,vertex.boneWeights);
    VertexShaderOutput input=(VertexShaderOutput)0; input.texcoord=vertex.texcoord; input.worldPosition=mul(skinnedPosition,graphTransform.World).xyz; input.normal=GraphSafeNormal(mul(graphObjectNormal,(float3x3)graphTransform.WorldInverseTranspose)); input.tangent=float4(GraphSafeNormal(mul(graphTangent,(float3x3)graphTransform.World)),vertex.tangent.w);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_7"
    float node7 = gParameter7.x;
#line 1 "ShaderGraphNode_8"
    float node8 = gParameter8.x;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_5"
    float3 node5 = graphObjectPosition;
#line 1 "ShaderGraphNode_12"
    float node12 = GraphCustom12(node5,node4,node8);
#line 1 "ShaderGraphNode_13"
    float3 node13 = GraphCustom13(node5,node12,node4,node8,node7);
    skinnedPosition.xyz += node13;
    graphObjectNormal = GraphSafeNormal(graphObjectNormal);
    VertexShaderOutput output=input;output.position=mul(skinnedPosition,graphTransform.WVP);output.worldPosition=mul(skinnedPosition,graphTransform.World).xyz;output.objectPosition=skinnedPosition.xyz;output.normal=GraphSafeNormal(mul(graphObjectNormal,(float3x3)graphTransform.WorldInverseTranspose));return output;
}
