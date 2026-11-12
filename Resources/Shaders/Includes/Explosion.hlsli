// 爆発のシェーダーグラフ（ExplosionFire / ExplosionSmoke / ExplosionDebris）の自作HLSLノードが使う関数。
// ノードの「HLSL本体」から呼び出す。定数バッファは持たず、値はすべてノードの入力で受け取る。
#ifndef CG2_EXPLOSION_FUNCTIONS
#define CG2_EXPLOSION_FUNCTIONS

float ExplosionHash3(float3 p) {
    p = frac(p * 0.3183099 + 0.1);
    p *= 17.0;
    return frac(p.x * p.y * p.z * (p.x + p.y + p.z));
}

// 3Dの連続ノイズ。0〜1。
float ExplosionNoise3(float3 p) {
    float3 i = floor(p), f = frac(p);
    float3 u = f * f * (3.0 - 2.0 * f);
    return lerp(lerp(lerp(ExplosionHash3(i + float3(0, 0, 0)), ExplosionHash3(i + float3(1, 0, 0)), u.x),
                     lerp(ExplosionHash3(i + float3(0, 1, 0)), ExplosionHash3(i + float3(1, 1, 0)), u.x), u.y),
                lerp(lerp(ExplosionHash3(i + float3(0, 0, 1)), ExplosionHash3(i + float3(1, 0, 1)), u.x),
                     lerp(ExplosionHash3(i + float3(0, 1, 1)), ExplosionHash3(i + float3(1, 1, 1)), u.x), u.y),
                u.z);
}

// 4段重ねのノイズ。もこもこした雲や炎の形に使う。0〜1。
float ExplosionFbm(float3 p) {
    float sum = 0.0, amplitude = 0.5;
    [unroll] for (int octave = 0; octave < 4; ++octave) {
        sum += ExplosionNoise3(p) * amplitude;
        p = p * 2.03 + float3(1.7, 9.2, 3.1);
        amplitude *= 0.5;
    }
    return sum / 0.9375;
}

// 表面の模様。経過秒とともに渦を巻きながら流れる。部品ごとにSeedで模様をずらす。
float ExplosionBillow(float3 objectPosition, float seed, float age) {
    float3 p = objectPosition * 2.8 + seed * 7.31;
    p.y -= age * 0.35;
    p.xz += float2(sin(age * 0.4 + seed), cos(age * 0.3 + seed)) * 0.4;
    return ExplosionFbm(p);
}

// 温度（0〜1）から炎の色へ。黒→赤→橙→黄→白。
float3 ExplosionFireColor(float t) {
    t = saturate(t);
    float3 color = lerp(float3(0.05, 0.01, 0.0), float3(0.9, 0.12, 0.02), smoothstep(0.0, 0.3, t));
    color = lerp(color, float3(1.0, 0.45, 0.06), smoothstep(0.25, 0.6, t));
    color = lerp(color, float3(1.0, 0.85, 0.35), smoothstep(0.55, 0.85, t));
    color = lerp(color, float3(1.0, 1.0, 0.92), smoothstep(0.85, 1.0, t));
    return color;
}

// 表面がカメラの方を向いているほど1。球の縁で0になる。
float ExplosionRim(float3 worldNormal, float3 worldPosition, float3 cameraPosition) {
    return saturate(dot(normalize(worldNormal), normalize(cameraPosition - worldPosition)));
}

// カメラの目の前を通る部分を薄くして、画面が煙や炎で塗りつぶされないようにする。
float ExplosionNearFade(float3 worldPosition, float3 cameraPosition) {
    return smoothstep(1.0, 6.0, distance(cameraPosition, worldPosition));
}
#endif
