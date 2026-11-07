// options.x picks how an instance draws:
// 0 solid color, 1 SDF text, 2 picture, 3 rounded box, 4 radial fill.
Texture2D<float4> atlas : register(t0);
SamplerState linearSampler : register(s0);
SamplerState pointSampler : register(s1);
struct Input {
    float4 position : SV_POSITION;
    float2 uv : TEXCOORD0;
    nointerpolation float4 bounds : TEXCOORD1;
    nointerpolation float4 fill : COLOR0;
    nointerpolation float4 outline : COLOR1;
    nointerpolation float4 shadow : COLOR2;
    nointerpolation float4 effects : TEXCOORD2;
    nointerpolation float4 options : TEXCOORD3;
    float2 local : TEXCOORD4;
    nointerpolation float2 size : TEXCOORD5;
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
float4 Picture(float2 uv,float nearest) {
    return nearest>0.5?atlas.Sample(pointSampler,uv):atlas.Sample(linearSampler,uv);
}
// effects: x corner radius and y border width in pixels, z 0 no gradient, 1 vertical, 2 horizontal.
float4 Box(Input input) {
    const float2 halfSize=input.size*0.5;
    const float2 p=(input.local-0.5)*input.size;
    const float radius=min(input.effects.x,min(halfSize.x,halfSize.y));
    const float2 q=abs(p)-halfSize+radius;
    const float distance=length(max(q,0))+min(max(q.x,q.y),0)-radius;
    float4 color=input.fill;
    if(input.effects.z>0.5) { color=lerp(input.fill,input.shadow,input.effects.z>1.5?input.local.x:input.local.y); }
    if(input.effects.y>0) { color=lerp(input.outline,color,saturate(0.5-(distance+input.effects.y))); }
    return Over(float4(0,0,0,0),color,saturate(0.5-distance));
}
// effects: x filled share, y start from the top as a share of a turn, z direction,
// w inner radius. options.y: 0 solid circle, 1 picture, 2 picture with nearest filtering.
float4 Radial(Input input) {
    const float2 p=input.local-0.5;
    float turn=frac(atan2(p.x,-p.y)/6.28318530718-input.effects.y);
    if(input.effects.z<0) { turn=1-turn; }
    const float edge=clamp(fwidth(turn),0.0001,0.01);
    float coverage=input.effects.x>=1?1:saturate((input.effects.x-turn)/edge+0.5);
    if(input.effects.x<=0) { coverage=0; }
    float4 color=input.fill;
    if(input.options.y>0.5) {
        const float4 picture=Picture(input.uv,input.options.y-1);
        color*=picture;
    } else {
        const float radius=length(p);
        const float width=max(fwidth(radius),0.0001);
        coverage*=saturate((0.5-radius)/width+0.5);
        if(input.effects.w>0) { coverage*=saturate((radius-input.effects.w*0.5)/width+0.5); }
    }
    return Over(float4(0,0,0,0),color,coverage);
}
float4 main(Input input) : SV_TARGET {
    if(input.options.x<0.5) { return float4(input.fill.rgb*input.fill.a,input.fill.a); }
    if(input.options.x>3.5) { return Radial(input); }
    if(input.options.x>2.5) { return Box(input); }
    if(input.options.x>1.5) {
        const float4 color=Picture(input.uv,input.options.y)*input.fill;
        return float4(color.rgb*color.a,color.a);
    }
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
