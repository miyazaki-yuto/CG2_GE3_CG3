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
    float4 gParameter10;
}
static const float gGraphCutoff = 0.500000;
#line 1 "ShaderGraphNode_7"
float2 GraphCustom7(float2 UV,float Amount,float Zoom,float2 Center){
float aspect=max(gGraphFrameSize.x,1)/max(gGraphFrameSize.y,1);
float2 p=(UV-Center)/max(Zoom,.1);
float2 radial=p*float2(aspect,1);
float r2=dot(radial,radial)*4;
float factor=Amount>=0?1+Amount*r2:rsqrt(1-Amount*r2*2);
return Center+p*factor;
}
#line 1 "ShaderGraphNode_9"
float4 GraphCustom9(float2 Warped,float4 Color){
return float4(Color.rgb*(all(Warped>=0)&&all(Warped<=1)?1:0),Color.a);
}
float4 GraphEvaluate(VertexShaderOutput input){
    float3 graphObjectPosition=input.objectPosition;float3 graphObjectNormal=input.normal;
    float2 graphScreenUV=input.texcoord;
    float4 transformedUV=mul(float4(input.texcoord,0,1),gUVTransform);
#line 1 "ShaderGraphNode_10"
    float node10 = gParameter10.x;
#line 1 "ShaderGraphNode_6"
    float2 node6 = gParameter6.xy;
#line 1 "ShaderGraphNode_5"
    float node5 = gParameter5.x;
#line 1 "ShaderGraphNode_4"
    float node4 = gParameter4.x;
#line 1 "ShaderGraphNode_2"
    float2 node2 = graphScreenUV;
#line 1 "ShaderGraphNode_7"
    float2 node7 = GraphCustom7(node2,node4,node5,node6);
#line 1 "ShaderGraphNode_8"
    float4 node8 = gTexture.SampleLevel(gSampler,GraphSceneUV(node7,gGraphView),0);
#line 1 "ShaderGraphNode_9"
    float4 node9 = GraphCustom9(node7,node8);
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
