// 爆発の画面効果：衝撃波の輪による映像のゆがみ、熱でゆらめく空気、色ずれ、画面の揺れ、閃光。
// トーンマッピング前のHDR映像に適用する。ExplosionShockwaveFeature.cppの定数と同じ並び。
Texture2D<float4> Source : register(t0);
RWTexture2D<float4> Output : register(u0);
SamplerState LinearClamp : register(s0);

static const uint kMaxBlasts = 4;
cbuffer Settings : register(b0) {
    uint Width;
    uint Height;
    float Time;
    uint Count;
    float ShakeX;      // 画面の揺れ（ピクセル）
    float ShakeY;
    float Flash;       // 画面全体の閃光 0〜
    float Aberration;  // 色ずれの量（ピクセル）
    float ShakeAmplitude; // 揺れの最大幅。画面の外が見えないように拡大する量に使う
    float3 Padding;
    // 爆発ごとに2つ。
    // ring = 中心X, 中心Y, 輪の半径, 輪の幅（すべてピクセル）
    // power = 輪の強さ, 熱のゆらぎの半径, ゆらぎの強さ, 中心の光
    float4 Ring[kMaxBlasts];
    float4 Power[kMaxBlasts];
};

float Hash(float2 p) {
    return frac(sin(dot(p, float2(127.1, 311.7))) * 43758.5453);
}
float Noise(float2 p) {
    float2 i = floor(p), f = frac(p), u = f * f * (3 - 2 * f);
    return lerp(lerp(Hash(i), Hash(i + float2(1, 0)), u.x), lerp(Hash(i + float2(0, 1)), Hash(i + 1), u.x), u.y);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (id.x >= Width || id.y >= Height)
        return;
    const float2 size = float2(Width, Height);
    const float2 pixel = float2(id.xy) + 0.5;
    float2 offset = float2(ShakeX, ShakeY);
    float ringLight = 0, centerLight = 0, ringAmount = 0;

    [loop] for (uint i = 0; i < Count && i < kMaxBlasts; ++i) {
        const float2 center = Ring[i].xy;
        const float2 delta = pixel - center;
        const float distance = max(length(delta), 1e-3);
        const float2 direction = delta / distance;

        // 衝撃波：輪の内側は中心へ、外側は外へ押し出される。レンズのように映像が曲がる。
        const float width = max(Ring[i].w, 1);
        const float x = (distance - Ring[i].z) / width;
        const float shell = exp(-x * x);
        offset -= direction * (Power[i].x * width * 0.9 * x * shell);
        ringLight += Power[i].x * shell * 0.25;
        ringAmount = max(ringAmount, Power[i].x * shell);

        // 火球の周りの空気が熱でゆらめく。
        if (Power[i].y > 0) {
            const float heat = saturate(1 - distance / Power[i].y);
            const float2 wobble = float2(Noise(pixel * 0.045 + float2(0, Time * 3.1)),
                                         Noise(pixel * 0.045 + float2(17.3, Time * 2.7))) - 0.5;
            offset += wobble * (Power[i].z * heat * heat);
        }
        // 爆心の白い光。
        const float glow = Power[i].y > 0 ? distance / (Power[i].y * 0.6) : 1e3;
        centerLight += Power[i].w * exp(-glow * glow);
    }

    // 揺れでずらしても画面の外が見えないよう、揺れと色ずれの分だけ少し拡大して読む。
    const float margin = ShakeAmplitude * 1.5 + Aberration + 2.0;
    const float zoom = 1.0 - 2.0 * margin / min(size.x, size.y);
    const float2 source = size * 0.5 + (pixel - offset - size * 0.5) * zoom;

    // エディターのゲームビューは、ビューより大きな画像の左上だけを使う。
    // 座標は画像全体の大きさで割り、ビューの範囲の外は読まない。
    uint textureWidth, textureHeight;
    Source.GetDimensions(textureWidth, textureHeight);
    const float2 textureSize = float2(textureWidth, textureHeight);
    const float2 fromCenter = source - size * 0.5;
    const float2 shift = (fromCenter / max(length(fromCenter), 1e-3)) * (Aberration + ringAmount * 6.0);
    const float2 low = 0.5, high = size - 0.5;
    float3 color;
    color.r = Source.SampleLevel(LinearClamp, clamp(source + shift, low, high) / textureSize, 0).r;
    color.g = Source.SampleLevel(LinearClamp, clamp(source, low, high) / textureSize, 0).g;
    color.b = Source.SampleLevel(LinearClamp, clamp(source - shift, low, high) / textureSize, 0).b;

    // 輪の縁が白く光り、閃光で画面全体が真っ白に飛ぶ。
    color += ringLight * float3(1.0, 0.95, 0.85);
    color += centerLight * float3(9.0, 7.5, 5.5);
    const float3 flashColor = float3(6.0, 5.5, 4.5);
    color = color * (1 + Flash * 1.5) + flashColor * Flash;
    Output[id.xy] = float4(max(color, 0), 1);
}
