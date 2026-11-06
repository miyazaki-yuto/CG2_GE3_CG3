#ifndef CG2_SHADER_GRAPH_COMMON
#define CG2_SHADER_GRAPH_COMMON
cbuffer GraphFrame : register(b5) { float gGraphTime; float gGraphDelta; float gGraphPreview; float gGraphFramePad; float4 gGraphCamera; float4 gGraphFrameSize; }
Texture2D<float4> gGraphTextures[8] : register(t7);
float2 GraphUV(float2 uv,float2 offset,float2 scale,float angle){float s=sin(angle),c=cos(angle);float2 p=(uv-.5)*scale;return float2(c*p.x-s*p.y,s*p.x+c*p.y)+.5+offset;}
float GraphHash(float2 p){return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453);}
float GraphNoise(float2 p){float2 i=floor(p),f=frac(p),u=f*f*(3-2*f);return lerp(lerp(GraphHash(i),GraphHash(i+float2(1,0)),u.x),lerp(GraphHash(i+float2(0,1)),GraphHash(i+1),u.x),u.y);}
float3 GraphSafeNormal(float3 n){return n*rsqrt(max(dot(n,n),1e-8));}
float3x3 GraphTBN(float3 normal,float4 tangent){float3 n=GraphSafeNormal(normal);float3 t=GraphSafeNormal(tangent.xyz-n*dot(tangent.xyz,n));return float3x3(t,GraphSafeNormal(cross(n,t))*(tangent.w<0?-1:1),n);}
float4 GraphTriplanar(Texture2D<float4> image,SamplerState samplerState,float3 p,float3 n,float scale,float sharpness){
    float3 weights=pow(max(abs(GraphSafeNormal(n)),1e-4),max(sharpness,1e-4));weights/=max(weights.x+weights.y+weights.z,1e-6);
    p*=scale;return image.SampleLevel(samplerState,p.yz,0)*weights.x+image.SampleLevel(samplerState,p.xz,0)*weights.y+image.SampleLevel(samplerState,p.xy,0)*weights.z;
}
float2 GraphSceneUV(float2 uv,float4 view){return clamp(uv*view.xy,.5,max(view.xy-.5,.5))/max(view.zw,1);}
#endif
