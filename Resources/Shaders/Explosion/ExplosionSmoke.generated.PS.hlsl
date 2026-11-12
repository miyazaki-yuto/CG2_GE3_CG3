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
#line 1 "ShaderGraphNode_15"
float GraphCustom15(float3 N,float3 WorldPosition,float3 Camera){
return ExplosionRim(N, WorldPosition, Camera);
}
#line 1 "ShaderGraphNode_16"
float GraphCustom16(float Opacity,float Rim,float Billow,float3 WorldPosition,float3 Camera){
return saturate(Opacity * smoothstep(0.02, 0.4, Rim) * saturate(0.45 + Billow) *
                ExplosionNearFade(WorldPosition, Camera));
}
#line 1 "ShaderGraphNode_18"
float4 GraphCustom18(float3 N,float Heat,float Billow){
float sky = saturate(normalize(N).y * 0.5 + 0.5);
float inner = Heat * saturate(1.15 - Billow) * saturate(1.2 - sky);
return float4(ExplosionFireColor(0.2 + 0.5 * Heat) * inner * (0.4 + 2.0 * Heat), 0.0);
}
#line 1 "ShaderGraphNode_17"
float4 GraphCustom17(float3 N,float4 Tint,float Billow){
float sky = saturate(normalize(N).y * 0.5 + 0.5);
return float4(Tint.rgb * lerp(0.22, 1.0, sky) * (0.55 + 0.5 * Billow), 1.0);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.position.xy/max(gGraphFrameSize.xy,1);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_11"
    float3 node11 = gGraphCamera.xyz;
#line 1 "ShaderGraphNode_10"
    float3 node10 = input.worldPosition;
#line 1 "ShaderGraphNode_8"
    float node8 = gParameter8.x;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_5"
    float3 node5 = graphObjectPosition;
#line 1 "ShaderGraphNode_12"
    float node12 = GraphCustom12(node5,node4,node8);
#line 1 "ShaderGraphNode_9"
    float3 node9 = GraphSafeNormal(input.normal);
#line 1 "ShaderGraphNode_15"
    float node15 = GraphCustom15(node9,node10,node11);
#line 1 "ShaderGraphNode_6"
    float node6 = gParameter6.x;
#line 1 "ShaderGraphNode_16"
    float node16 = GraphCustom16(node6,node15,node12,node10,node11);
#line 1 "ShaderGraphNode_3"
    float node3 = gParameter3.x;
#line 1 "ShaderGraphNode_18"
    float4 node18 = GraphCustom18(node9,node3,node12);
#line 1 "ShaderGraphNode_2"
    float4 node2 = gParameter2;
#line 1 "ShaderGraphNode_17"
    float4 node17 = GraphCustom17(node9,node2,node12);
#line 1 "ShaderGraphNode_19"
    float4 node19 = node17 + node18;
    float4 graphColor = node19;
    float graphAlpha = node16;
    graphColor.a = saturate(graphAlpha);
    return graphColor;
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
