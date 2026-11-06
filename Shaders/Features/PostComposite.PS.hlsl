Texture2D<float4> originalImage:register(t0);
Texture2D<float4> processedImage:register(t1);
SamplerState linearClamp:register(s0);
cbuffer Settings:register(b0){float weight;float2 uvScale;float padding;}
float4 main(float4 position:SV_POSITION,float2 uv:TEXCOORD0):SV_TARGET0{return lerp(originalImage.SampleLevel(linearClamp,uv*uvScale,0),processedImage.SampleLevel(linearClamp,uv*uvScale,0),saturate(weight));}
