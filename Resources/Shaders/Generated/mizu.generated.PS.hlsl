#include "../../../Shaders/ShaderSurface.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter3;
    float4 gParameter12;
    float4 gParameter15;
    float4 gParameter16;
    float4 gParameter21;
}
static const float gGraphCutoff = 0.500000;
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.position.xy/max(gGraphFrameSize.xy,1);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_16"
    float node16 = gParameter16.x;
#line 1 "ShaderGraphNode_15"
    float node15 = gParameter15.x;
#line 1 "ShaderGraphNode_3"
    float2 node3 = gParameter3.xy;
#line 1 "ShaderGraphNode_2"
    float node2 = gGraphTime;
#line 1 "ShaderGraphNode_4"
    float2 node4 = (node2).xx * node3;
#line 1 "ShaderGraphNode_5"
    float2 node5 = GraphUV(transformedUV.xy,node4,float2(1,1),0);
#line 1 "ShaderGraphNode_10"
    float node10 = GraphNoise(node5);
#line 1 "ShaderGraphNode_9"
    float4 node9 = gGraphTextures[1].Sample(gSampler,node5);
#line 1 "ShaderGraphNode_11"
    float4 node11 = node9 * (node10).xxxx;
#line 1 "ShaderGraphNode_12"
    float4 node12 = gParameter12;
#line 1 "ShaderGraphNode_8"
    float4 node8 = gGraphTextures[0].Sample(gSampler,node5);
#line 1 "ShaderGraphNode_13"
    float4 node13 = node8 * node12;
#line 1 "ShaderGraphNode_14"
    float4 node14 = lerp(node13,node11,saturate(node15));
    float4 graphColor = node14;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    float3 graphNormal = GraphSafeNormal(mul(float3(0,0,1),GraphTBN(input.normal,input.tangent)));
    float4 graphLit = EvaluateSurface(input,graphColor,graphNormal,gMaterialMetallic,node16,gEnableLighting!=0,kLightingModePBR,saturate(1));
    return float4(graphLit.rgb+float3(0,0,0),graphColor.a);
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
