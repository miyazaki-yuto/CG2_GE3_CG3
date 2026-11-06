#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
cbuffer GraphViewport:register(b6){float4 gGraphView;}
Texture2D<float> gGraphDepth:register(t1);Texture2D<float4> gGraphOriginal:register(t2);cbuffer GraphDepthParameters:register(b8){float4 gGraphDepthParameters;}
float GraphLinearDepth(float z){float n=gGraphDepthParameters.x,f=gGraphDepthParameters.y;return gGraphDepthParameters.z>.5?lerp(n,f,z):n*f/max(f-z*(f-n),1e-6); }
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter7;
    float4 gParameter8;
}
static const float gGraphCutoff = 0.500000;
#line 1 "ShaderGraphNode_10"
float4 GraphCustom10(float2 UV,float2 Step,float Radius){
float4 sum=0; const float w[5]={.0625,.25,.375,.25,.0625}; [unroll] for(int i=0;i<5;++i){float2 uv=UV+Step*Radius*(i-2); sum+=w[i]*gTexture.SampleLevel(gSampler,GraphSceneUV(uv,gGraphView),0);} return sum;
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.texcoord;
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_7"
    float node7 = gParameter7.x;
#line 1 "ShaderGraphNode_8"
    float2 node8 = gParameter8.xy;
#line 1 "ShaderGraphNode_6"
    float2 node6 = (1.0/max(gGraphFrameSize.xy,float2(1,1)));
#line 1 "ShaderGraphNode_9"
    float2 node9 = node6 * node8;
#line 1 "ShaderGraphNode_5"
    float2 node5 = graphScreenUV;
#line 1 "ShaderGraphNode_10"
    float4 node10 = GraphCustom10(node5,node9,node7);
    float4 graphColor = node10;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return graphColor;
}
RWTexture2D<float4> gGraphOutput:register(u0);
[numthreads(8,8,1)] void main(uint3 tid:SV_DispatchThreadID){uint width,height;gGraphOutput.GetDimensions(width,height);if(tid.x>=gGraphView.x||tid.y>=gGraphView.y)return;VertexShaderOutput input=(VertexShaderOutput)0;input.texcoord=(float2(tid.xy)+.5)/gGraphView.xy;gGraphOutput[tid.xy]=GraphEvaluate(input);}
