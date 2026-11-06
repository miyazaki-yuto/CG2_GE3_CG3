#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
cbuffer GraphViewport:register(b6){float4 gGraphView;}
Texture2D<float> gGraphDepth:register(t1);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter4;
    float4 gParameter5;
    float4 gParameter6;
    float4 gParameter7;
    float4 gParameter8;
    float4 gParameter9;
    float4 gParameter10;
    float4 gParameter11;
    float4 gParameter12;
    float4 gParameter13;
    float4 gParameter20;
}
static const float gGraphCutoff = 0.500000;
#line 1 "ShaderGraphNode_14"
float2 GraphCustom14(float2 UV,float Curve){
float2 p=UV*2-1;
return (p*(1+Curve*dot(p,p)))*.5+.5;
}
#line 1 "ShaderGraphNode_17"
float4 GraphCustom17(float2 UV,float4 Color,float Lines,float Scan,float Mask){
float2 size=max(gGraphFrameSize.xy,1);
float scan=1-Scan*(.5+.5*sin(UV.y*min(Lines,size.y*.5)*6.2831853));
float stripe=fmod(floor(UV.x*size.x),3);
float3 phosphor=float3(stripe<.5,abs(stripe-1)<.5,stripe>1.5);
return float4(Color.rgb*scan*lerp(float3(1,1,1),phosphor,Mask),Color.a);
}
#line 1 "ShaderGraphNode_18"
float4 GraphCustom18(float2 UV,float4 Color,float Noise,float Flicker,float Speed,float Time){
float t=Time*Speed;
float3 rgb=Color.rgb*(1+Flicker*sin(t*60));
rgb+=(GraphHash(floor(UV*max(gGraphFrameSize.xy,1))+floor(t*60))-.5)*Noise;
return float4(max(rgb,0),Color.a);
}
#line 1 "ShaderGraphNode_19"
float4 GraphCustom19(float2 UV,float2 Warped,float4 Color,float Vignette,float Brightness,float4 Tint){
float2 p=UV*2-1;
float inside=all(Warped>=0)&&all(Warped<=1)?1:0;
float3 rgb=Color.rgb*(1-Vignette*saturate(dot(p,p)*.5))*Tint.rgb*Brightness;
return float4(rgb*inside,Color.a);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.texcoord;
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_20"
    float node20 = gParameter20.x;
#line 1 "ShaderGraphNode_13"
    float4 node13 = gParameter13;
#line 1 "ShaderGraphNode_12"
    float node12 = gParameter12.x;
#line 1 "ShaderGraphNode_8"
    float node8 = gParameter8.x;
#line 1 "ShaderGraphNode_16"
    float node16 = gGraphTime;
#line 1 "ShaderGraphNode_11"
    float node11 = gParameter11.x;
#line 1 "ShaderGraphNode_10"
    float node10 = gParameter10.x;
#line 1 "ShaderGraphNode_9"
    float node9 = gParameter9.x;
#line 1 "ShaderGraphNode_7"
    float node7 = gParameter7.x;
#line 1 "ShaderGraphNode_6"
    float node6 = gParameter6.x;
#line 1 "ShaderGraphNode_5"
    float node5 = gParameter5.x;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_2"
    float2 node2 = graphScreenUV;
#line 1 "ShaderGraphNode_14"
    float2 node14 = GraphCustom14(node2,node4);
#line 1 "ShaderGraphNode_15"
    float4 node15 = gTexture.SampleLevel(gSampler,GraphSceneUV(node14,gGraphView),0);
#line 1 "ShaderGraphNode_17"
    float4 node17 = GraphCustom17(node2,node15,node5,node6,node7);
#line 1 "ShaderGraphNode_18"
    float4 node18 = GraphCustom18(node2,node17,node9,node10,node11,node16);
#line 1 "ShaderGraphNode_19"
    float4 node19 = GraphCustom19(node2,node14,node18,node8,node12,node13);
#line 1 "ShaderGraphNode_3"
    float4 node3 = gTexture.SampleLevel(gSampler,GraphSceneUV(node2,gGraphView),0);
#line 1 "ShaderGraphNode_21"
    float4 node21 = lerp(node3,node19,saturate(node20));
    float4 graphColor = node21;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return graphColor;
}
RWTexture2D<float4> gGraphOutput:register(u0);
[numthreads(8,8,1)] void main(uint3 tid:SV_DispatchThreadID){uint width,height;gGraphOutput.GetDimensions(width,height);if(tid.x>=gGraphView.x||tid.y>=gGraphView.y)return;VertexShaderOutput input=(VertexShaderOutput)0;input.texcoord=(float2(tid.xy)+.5)/gGraphView.xy;gGraphOutput[tid.xy]=GraphEvaluate(input);}
