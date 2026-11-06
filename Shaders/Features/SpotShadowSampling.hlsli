Texture2DArray<float> gSpotShadowMap : register(t6);
float CalculateSpotShadow(float3 position,float3 normal,float3 toLight,int lightIndex) {
    int slice=-1;[unroll]for(int i=0;i<4;++i)if(i<gSpotShadowCount&&gSpotShadowIndices[i]==lightIndex)slice=i;
    if(slice<0)return 1;
    float4 clip=mul(float4(position,1),gSpotShadowMatrices[slice]);if(clip.w<=0)return 1;
    float3 p=clip.xyz/clip.w;float2 uv=float2(p.x*.5+.5,-p.y*.5+.5);
    if(any(uv<=0)||any(uv>=1)||p.z<=0||p.z>=1)return 1;
    float bias=max(gSpotShadowBias*(1-saturate(dot(normal,toLight))),gSpotShadowBias*.25);float sum=0;
    [unroll]for(int y=-1;y<=1;++y)[unroll]for(int x=-1;x<=1;++x)sum+=gSpotShadowMap.SampleCmpLevelZero(gShadowSampler,float3(uv+float2(x,y)*gSpotShadowTexelSize,slice),p.z-bias);
    return sum/9;
}

