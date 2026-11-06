Texture2D<float4> Source : register(t0);
RWTexture2D<float4> Output : register(u0);
cbuffer Settings : register(b0) { uint Width, Height; float Exposure, Saturation; float Red, Green, Blue, Padding; };
[numthreads(8,8,1)]
void main(uint3 id : SV_DispatchThreadID) {
    if(id.x>=Width||id.y>=Height)return;
    float4 c=Source.Load(int3(id.xy,0));
    float gray=dot(c.rgb,float3(.2126,.7152,.0722));
    c.rgb=max(lerp(gray.xxx,c.rgb,Saturation)*exp2(Exposure)*float3(Red,Green,Blue),0);
    Output[id.xy]=c;
}
