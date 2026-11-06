#include "../../../Shaders/ShaderSurface.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter3;
    float4 gParameter5;
}
static const float gGraphCutoff = 0.500000;
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.position.xy/max(gGraphFrameSize.xy,1);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_3"
    float3 node3 = gParameter3.xyz;
#line 1 "ShaderGraphNode_2"
    float node2 = pow(saturate(1-dot(GraphSafeNormal(GraphSafeNormal(input.normal)),GraphSafeNormal(GraphSafeNormal(gGraphCamera.xyz-input.worldPosition)))),max(5,1e-4));
#line 1 "ShaderGraphNode_4"
    float3 node4 = (node2).xxx * node3;
#line 1 "ShaderGraphNode_5"
    float4 node5 = gParameter5;
    float4 graphColor = node5;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    float3 graphNormal = GraphSafeNormal(mul(float3(0,0,1),GraphTBN(input.normal,input.tangent)));
    float4 graphLit = EvaluateSurface(input,graphColor,graphNormal,gMaterialMetallic,gMaterialRoughness,gEnableLighting!=0,kLightingModePBR,saturate(1));
    return float4(graphLit.rgb+node4,graphColor.a);
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
