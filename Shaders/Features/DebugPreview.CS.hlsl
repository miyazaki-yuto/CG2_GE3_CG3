Texture2D<float4> Source2D : register(t0);
Texture2DArray<float> SourceArray : register(t1);
RWTexture2D<float4> Output : register(u0);
cbuffer Settings : register(b0) { uint Width, Height, SourceWidth, SourceHeight, Layer, IsDepth; };
[numthreads(8,8,1)]
void Preview2D(uint3 id:SV_DispatchThreadID) {
    if(id.x>=Width||id.y>=Height)return;
    uint2 p=min(uint2((float2(id.xy)+.5)/float2(Width,Height)*float2(SourceWidth,SourceHeight)),uint2(SourceWidth-1,SourceHeight-1));
    float3 color=Source2D.Load(int3(p,0)).rgb;
    color=IsDepth?pow(saturate(1-color.rrr),.25):color/(1+max(color,0));
    Output[id.xy]=float4(color,1);
}
[numthreads(8,8,1)]
void PreviewArray(uint3 id:SV_DispatchThreadID) {
    if(id.x>=Width||id.y>=Height)return;
    uint2 p=min(uint2((float2(id.xy)+.5)/float2(Width,Height)*float2(SourceWidth,SourceHeight)),uint2(SourceWidth-1,SourceHeight-1));
    float d=pow(saturate(1-SourceArray.Load(int4(p,Layer,0))),.25);
    Output[id.xy]=float4(d,d,d,1);
}
