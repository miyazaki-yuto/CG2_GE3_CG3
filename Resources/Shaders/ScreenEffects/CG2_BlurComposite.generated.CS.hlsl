#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
cbuffer GraphViewport:register(b6){float4 gGraphView;}
Texture2D<float> gGraphDepth:register(t1);Texture2D<float4> gGraphOriginal:register(t2);cbuffer GraphDepthParameters:register(b8){float4 gGraphDepthParameters;}
float GraphLinearDepth(float z){float n=gGraphDepthParameters.x,f=gGraphDepthParameters.y;return gGraphDepthParameters.z>.5?lerp(n,f,z):n*f/max(f-z*(f-n),1e-6); }
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter7;
}
static const float gGraphCutoff = 0.500000;
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.texcoord;
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_7"
    float node7 = gParameter7.x;
#line 1 "ShaderGraphNode_6"
    float4 node6 = gTexture.SampleLevel(gSampler,GraphSceneUV(graphScreenUV,gGraphView),0);
#line 1 "ShaderGraphNode_5"
    float4 node5 = gGraphOriginal.SampleLevel(gSampler,GraphSceneUV(graphScreenUV,gGraphView),0);
#line 1 "ShaderGraphNode_8"
    float4 node8 = lerp(node5,node6,saturate(node7));
    float4 graphColor = node8;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return graphColor;
}
RWTexture2D<float4> gGraphOutput:register(u0);
[numthreads(8,8,1)] void main(uint3 tid:SV_DispatchThreadID){uint width,height;gGraphOutput.GetDimensions(width,height);if(tid.x>=gGraphView.x||tid.y>=gGraphView.y)return;VertexShaderOutput input=(VertexShaderOutput)0;input.texcoord=(float2(tid.xy)+.5)/gGraphView.xy;gGraphOutput[tid.xy]=GraphEvaluate(input);}
