Texture2D<float4> atlas : register(t0);
SamplerState linearSampler : register(s0);
struct Input {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    nointerpolation float4 bounds : TEXCOORD1;
    nointerpolation float4 fill : COLOR0;
    nointerpolation float4 outline : COLOR1;
    nointerpolation float4 shadow : COLOR2;
    nointerpolation float4 effects : TEXCOORD2;
    nointerpolation float4 options : TEXCOORD3;
};
float Distance(float2 uv,float4 bounds) {
    const float2 halfTexel=float2(0.5/1024,0.5/1024);
    const float distance=atlas.Sample(linearSampler,clamp(uv,bounds.xy+halfTexel,bounds.zw-halfTexel)).r;
    return all(uv>=bounds.xy)&&all(uv<=bounds.zw)?distance:0;
}
float4 Over(float4 base,float4 color,float coverage) {
    const float alpha=saturate(color.a*coverage);
    return float4(color.rgb*alpha,alpha)+base*(1-alpha);
}
float4 main(Input input) : SV_TARGET {
    if(input.options.x<0.5) { return float4(input.fill.rgb*input.fill.a,input.fill.a); }
    const float distance=Distance(input.uv,input.bounds);
    const float aa=max(fwidth(distance)*0.6,0.5/255);
    const float fill=smoothstep(0.5-aa,0.5+aa,distance);
    const float outline=smoothstep(0.5-input.effects.x-aa,0.5-input.effects.x+aa,distance);
    float shadow=0;
    if(input.shadow.a>0) { const float shifted=Distance(input.uv-input.effects.yz,input.bounds);const float softness=max(input.effects.w,aa);shadow=smoothstep(0.5-softness,0.5+softness,shifted); }
    float4 result=Over(float4(0,0,0,0),input.shadow,shadow);
    result=Over(result,input.outline,outline);
    return Over(result,input.fill,fill);
}
