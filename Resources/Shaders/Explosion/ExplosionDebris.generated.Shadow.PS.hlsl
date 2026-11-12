#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter2;
    float4 gParameter3;
    float4 gParameter4;
    float4 gParameter9;
}
static const float gGraphCutoff = 0.500000;
#include "../Includes/Explosion.hlsli"
#line 1 "ShaderGraphNode_6"
float GraphCustom6(float3 P,float Seed){
return ExplosionFbm(P * 3.0 + Seed * 5.7);
}
#line 1 "ShaderGraphNode_7"
float4 GraphCustom7(float4 Tint,float Grain){
return float4(Tint.rgb * (0.55 + 0.45 * Grain), 1.0);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.position.xy/max(gGraphFrameSize.xy,1);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_5"
    float3 node5 = graphObjectPosition;
#line 1 "ShaderGraphNode_6"
    float node6 = GraphCustom6(node5,node4);
#line 1 "ShaderGraphNode_2"
    float4 node2 = gParameter2;
#line 1 "ShaderGraphNode_7"
    float4 node7 = GraphCustom7(node2,node6);
    float4 graphColor = node7;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return float4(0,0,0,0);
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
