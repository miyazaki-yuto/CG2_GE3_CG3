cbuffer Canvas : register(b0) { float2 canvasSize; float2 targetSize; };
struct Input {
    float4 rect : RECT;
    float4 uvRect : TEXCOORD0;
    float4 fill : COLOR0;
    float4 outline : COLOR1;
    float4 shadow : COLOR2;
    float4 effects : EFFECT;
    float4 options : OPTIONS;
};
struct Output {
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
Output main(Input input,uint vertex : SV_VertexID) {
    const float2 corners[6]={float2(0,0),float2(1,0),float2(0,1),float2(0,1),float2(1,0),float2(1,1)};
    const float2 corner=corners[vertex];
    Output output;
    float2 pixel=input.rect.xy+corner*input.rect.zw;
    output.position=float4(pixel.x/canvasSize.x*2-1,1-pixel.y/canvasSize.y*2,0,1);
    // The geometry may extend for the shadow. options.zw is the extra padding in UV units.
    output.uv=input.uvRect.xy-input.options.zw+corner*(input.uvRect.zw+2*input.options.zw);
    output.bounds=float4(input.uvRect.xy,input.uvRect.xy+input.uvRect.zw);
    output.fill=input.fill;output.outline=input.outline;output.shadow=input.shadow;output.effects=input.effects;output.options=input.options;
    output.local=corner;
    output.size=input.rect.zw;
    return output;
}
