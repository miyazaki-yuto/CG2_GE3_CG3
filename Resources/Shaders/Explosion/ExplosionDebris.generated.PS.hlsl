#include "../../../Shaders/ShaderSurface.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter2;
    float4 gParameter3;
    float4 gParameter4;
    float4 gParameter9;
}
static const float gGraphCutoff = 0.500000;
#include "../Includes/Explosion.hlsli"
#line 1 "ShaderGraphNode_8"
float3 GraphCustom8(float3 P,float Seed,float Heat){
float3 p = P * 3.0 + Seed * 5.7;
float crack = 1.0 - saturate(abs(ExplosionFbm(p * 1.7) - 0.5) * 9.0);
return ExplosionFireColor(0.45 + 0.55 * Heat) * (crack * 0.8 + 0.25) * Heat * 6.0;
}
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
#line 1 "ShaderGraphNode_3"
    float node3 = gParameter3.x;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_5"
    float3 node5 = graphObjectPosition;
#line 1 "ShaderGraphNode_8"
    float3 node8 = GraphCustom8(node5,node4,node3);
#line 1 "ShaderGraphNode_9"
    float node9 = gParameter9.x;
#line 1 "ShaderGraphNode_6"
    float node6 = GraphCustom6(node5,node4);
#line 1 "ShaderGraphNode_2"
    float4 node2 = gParameter2;
#line 1 "ShaderGraphNode_7"
    float4 node7 = GraphCustom7(node2,node6);
    float4 graphColor = node7;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    float3 graphNormal = GraphSafeNormal(mul(float3(0,0,1),GraphTBN(input.normal,input.tangent)));
    float4 graphLit = EvaluateSurface(input,graphColor,graphNormal,gMaterialMetallic,node9,gEnableLighting!=0,kLightingModePBR,saturate(1));
    return float4(graphLit.rgb+node8,graphColor.a);
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
