#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
cbuffer GraphViewport:register(b6){float4 gGraphView;}
Texture2D<float> gGraphDepth:register(t1);Texture2D<float4> gGraphOriginal:register(t2);cbuffer GraphDepthParameters:register(b8){float4 gGraphDepthParameters;}
float GraphLinearDepth(float z){float n=gGraphDepthParameters.x,f=gGraphDepthParameters.y;return gGraphDepthParameters.z>.5?lerp(n,f,z):n*f/max(f-z*(f-n),1e-6); }
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter4;
    float4 gParameter5;
    float4 gParameter6;
    float4 gParameter10;
}
static const float gGraphCutoff = 0.500000;
#line 1 "ShaderGraphNode_8"
float2 GraphCustom8(float2 UV,float Amount,float Frequency,float Speed,float Time){
float t=Time*Speed;
float2 wave=float2(sin(UV.y*Frequency+t*2),cos(UV.x*Frequency*.73-t*1.7));
return UV+wave*Amount/max(gGraphFrameSize.xy,1);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.texcoord;
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_10"
    float node10 = gParameter10.x;
#line 1 "ShaderGraphNode_7"
    float node7 = gGraphTime;
#line 1 "ShaderGraphNode_6"
    float node6 = gParameter6.x;
#line 1 "ShaderGraphNode_5"
    float node5 = gParameter5.x;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_2"
    float2 node2 = graphScreenUV;
#line 1 "ShaderGraphNode_8"
    float2 node8 = GraphCustom8(node2,node4,node5,node6,node7);
#line 1 "ShaderGraphNode_9"
    float4 node9 = gTexture.SampleLevel(gSampler,GraphSceneUV(node8,gGraphView),0);
#line 1 "ShaderGraphNode_3"
    float4 node3 = gTexture.SampleLevel(gSampler,GraphSceneUV(node2,gGraphView),0);
#line 1 "ShaderGraphNode_11"
    float4 node11 = lerp(node3,node9,saturate(node10));
    float4 graphColor = node11;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return graphColor;
}
RWTexture2D<float4> gGraphOutput:register(u0);
[numthreads(8,8,1)] void main(uint3 tid:SV_DispatchThreadID){uint width,height;gGraphOutput.GetDimensions(width,height);if(tid.x>=gGraphView.x||tid.y>=gGraphView.y)return;VertexShaderOutput input=(VertexShaderOutput)0;input.texcoord=(float2(tid.xy)+.5)/gGraphView.xy;gGraphOutput[tid.xy]=GraphEvaluate(input);}
