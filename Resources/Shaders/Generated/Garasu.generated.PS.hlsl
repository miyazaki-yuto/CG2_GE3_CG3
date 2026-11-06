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
#line 1 "ShaderGraphNode_4"
float2 GraphCustom4(float2 UV,float2 Offset,float3 N,float3 V,float2 LocalUV,float Strength,float Scale){
float3 v=GraphSafeNormal(V),n=GraphSafeNormal(N);
float3 up=abs(v.y)>.99?float3(0,0,1):float3(0,1,0);
float3 right=GraphSafeNormal(cross(up,v));
float3 cameraUp=GraphSafeNormal(cross(v,right));
float2 bend=float2(dot(n,right),-dot(n,cameraUp));
float2 ripple=sin(LocalUV.yx*max(Scale,.1)*6.2831853)*.35;
return UV+Offset+(bend+ripple)*Strength;
}
#line 1 "ShaderGraphNode_16"
float2 GraphCustom16(float2 UV,float2 LocalUV,float Amount){
return UV-(LocalUV-.5)*2*Amount/max(gGraphFrameSize.xy,1);
}
#line 1 "ShaderGraphNode_15"
float2 GraphCustom15(float2 UV,float2 LocalUV,float Amount){
return UV+(LocalUV-.5)*2*Amount/max(gGraphFrameSize.xy,1);
}
#line 1 "ShaderGraphNode_19"
float4 GraphCustom19(float4 R,float4 G,float4 B,float Opacity){
return float4(R.r,G.g,B.b,saturate(Opacity));
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.position.xy/max(gGraphFrameSize.xy,1);
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_6"
    float4 node6 = gParameter6;
#line 1 "ShaderGraphNode_14"
    float node14 = gParameter14.x;
#line 1 "ShaderGraphNode_13"
    float node13 = gParameter13.x;
#line 1 "ShaderGraphNode_10"
    float2 node10 = transformedUV.xy;
#line 1 "ShaderGraphNode_12"
    float node12 = gParameter12.x;
#line 1 "ShaderGraphNode_11"
    float node11 = gParameter11.x;
#line 1 "ShaderGraphNode_9"
    float3 node9 = GraphSafeNormal(gGraphCamera.xyz-input.worldPosition);
#line 1 "ShaderGraphNode_8"
    float3 node8 = GraphSafeNormal(input.normal);
#line 1 "ShaderGraphNode_3"
    float2 node3 = gParameter3.xy;
#line 1 "ShaderGraphNode_2"
    float2 node2 = graphScreenUV;
#line 1 "ShaderGraphNode_4"
    float2 node4 = GraphCustom4(node2,node3,node8,node9,node10,node11,node12);
#line 1 "ShaderGraphNode_16"
    float2 node16 = GraphCustom16(node4,node10,node13);
#line 1 "ShaderGraphNode_18"
    float4 node18 = gGraphSceneColor.SampleLevel(gSampler,GraphSceneUV(node16,gGraphFrameSize),0);
#line 1 "ShaderGraphNode_5"
    float4 node5 = gGraphSceneColor.SampleLevel(gSampler,GraphSceneUV(node4,gGraphFrameSize),0);
#line 1 "ShaderGraphNode_15"
    float2 node15 = GraphCustom15(node4,node10,node13);
#line 1 "ShaderGraphNode_17"
    float4 node17 = gGraphSceneColor.SampleLevel(gSampler,GraphSceneUV(node15,gGraphFrameSize),0);
#line 1 "ShaderGraphNode_19"
    float4 node19 = GraphCustom19(node17,node5,node18,node14);
#line 1 "ShaderGraphNode_7"
    float4 node7 = node19 * node6;
    float4 graphColor = node7;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return graphColor;
}
float4 main(VertexShaderOutput input):SV_TARGET0{return GraphEvaluate(input);}
