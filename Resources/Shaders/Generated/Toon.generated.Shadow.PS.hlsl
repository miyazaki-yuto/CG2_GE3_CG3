#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
Texture2D<float4> gGraphSceneColor:register(t15);Texture2D<float> gGraphSceneDepth:register(t16);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter4;
    float4 gParameter5;
    float4 gParameter6;
    float4 gParameter7;
    float4 gParameter8;
}
static const float gGraphCutoff = 0.500000;
#line 1 "ShaderGraphNode_3"
float4 GraphCustom3(float3 N,float4 BaseColor,float4 ShadowColor,float Steps,float Brightness,float3 LightDirection,float4 TextureColor){
float light=saturate(dot(GraphSafeNormal(N),GraphSafeNormal(LightDirection)));
float steps=max(1.0,floor(Steps));
float band=floor(light*steps)/steps;
return float4((ShadowColor.rgb*ShadowColor.a+BaseColor.rgb*band)*TextureColor.rgb*max(Brightness,0.0),BaseColor.a*TextureColor.a);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.position.xy/max(gGraphFrameSize.xy,1);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_10"
    float4 node10 = gGraphTextures[0].Sample(gSampler,transformedUV.xy);
#line 1 "ShaderGraphNode_8"
    float3 node8 = gParameter8.xyz;
#line 1 "ShaderGraphNode_7"
    float node7 = gParameter7.x;
#line 1 "ShaderGraphNode_6"
    float node6 = gParameter6.x;
#line 1 "ShaderGraphNode_5"
    float4 node5 = gParameter5;
#line 1 "ShaderGraphNode_4"
    float4 node4 = gParameter4;
#line 1 "ShaderGraphNode_2"
    float3 node2 = GraphSafeNormal(input.normal);
#line 1 "ShaderGraphNode_3"
    float4 node3 = GraphCustom3(node2,node4,node5,node6,node7,node8,node10);
    float4 graphColor = node3;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return float4(0,0,0,0);
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
