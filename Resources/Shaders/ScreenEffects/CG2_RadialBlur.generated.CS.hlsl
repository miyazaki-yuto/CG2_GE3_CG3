#include "../../../Shaders/Object3d.hlsli"
#include "../../../Shaders/ShaderGraphCommon.hlsli"
Texture2D<float4> gTexture:register(t0);
SamplerState gSampler:register(s0);
cbuffer GraphViewport:register(b6){float4 gGraphView;}
Texture2D<float> gGraphDepth:register(t1);
cbuffer CustomMaterialParameters:register(b3){
    float4 gParameter4;
    float4 gParameter5;
    float4 gParameter7;
}
static const float gGraphCutoff = 0.500000;
#line 1 "ShaderGraphNode_6"
float4 GraphCustom6(float2 UV,float4 Color,float Amount,float2 Center){
float4 sum=Color;
float2 direction=(UV-Center)*Amount;
[unroll] for(int i=1;i<8;++i){
    float2 sampleUV=UV-direction*(i/7.0);
    sum+=gTexture.SampleLevel(gSampler,GraphSceneUV(sampleUV,gGraphFrameSize),0);
}
return float4(sum.rgb/8,Color.a);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.texcoord;
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_7"
    float node7 = gParameter7.x;
#line 1 "ShaderGraphNode_5"
    float2 node5 = gParameter5.xy;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_2"
    float2 node2 = graphScreenUV;
#line 1 "ShaderGraphNode_3"
    float4 node3 = gTexture.SampleLevel(gSampler,GraphSceneUV(node2,gGraphView),0);
#line 1 "ShaderGraphNode_6"
    float4 node6 = GraphCustom6(node2,node3,node4,node5);
#line 1 "ShaderGraphNode_8"
    float4 node8 = lerp(node3,node6,saturate(node7));
    float4 graphColor = node8;
    float graphAlpha = -1;
    graphColor.a = graphColor.a;
    return graphColor;
}
RWTexture2D<float4> gGraphOutput:register(u0);
[numthreads(8,8,1)] void main(uint3 tid:SV_DispatchThreadID){uint width,height;gGraphOutput.GetDimensions(width,height);if(tid.x>=gGraphView.x||tid.y>=gGraphView.y)return;VertexShaderOutput input=(VertexShaderOutput)0;input.texcoord=(float2(tid.xy)+.5)/gGraphView.xy;gGraphOutput[tid.xy]=GraphEvaluate(input);}
