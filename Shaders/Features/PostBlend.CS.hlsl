Texture2D<float4> originalImage:register(t0);
Texture2D<float4> processedImage:register(t1);
RWTexture2D<float4> outputImage:register(u0);
cbuffer Settings:register(b0){float weight;uint width;uint height;uint padding;}
[numthreads(8,8,1)]void main(uint3 p:SV_DispatchThreadID){if(p.x>=width||p.y>=height)return;outputImage[p.xy]=lerp(originalImage.Load(int3(p.xy,0)),processedImage.Load(int3(p.xy,0)),saturate(weight));}
