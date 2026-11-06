#include "ShaderGraphEditor.h"
#include "TeamWorkspace.h"

// The presets are ordinary editable graphs. Parameters stay outside the HLSL nodes,
// so the simple controls, generated programs and hand-edited graphs share one source.
void ShaderGraphEditor::CreateScreenEffect(Preset preset) {
    using T = NodeType;
    using V = ValueType;
    using C = ShaderParameterPresentation::Control;
    EndEdit();
    const auto before = Capture();
    const auto history = undo_, redo = redo_;
    nodes_.clear();
    comments_.clear();
    selectedComments_.clear();
    selection_.clear();
    nextNodeId_ = 1;
    settings_ = {Domain::PostProcess, Blend::Opaque, false, false, .5f};
    Node out;
    out.id = nextNodeId_++;
    out.type = T::PostOutput;
    out.name = "画面効果出力";
    out.propertyId = TeamWorkspace::NewIdentity();
    nodes_.push_back(out);
    std::string error;
    bool ok = true;
    const auto node = [&](T type, const char* name) {
        const int id = AddNode(type);
        RenameNode(id, name);
        return id;
    };
    const auto wire = [&](int from, int to, const char* input) {
        if (ok)
            ok = Connect(from, "Value", to, input, error);
    };
    const auto parameter = [&](T type, const char* name, std::array<float, 4> value, float low,
                               float high, const char* description, const char* category = "演出") {
        const int id = node(type, name);
        SetValue(id, value);
        auto ui = FindNode(id)->presentation;
        ui.exposed = true;
        ui.displayName = name;
        ui.description = description;
        ui.category = category;
        ui.range = type != T::Color;
        ui.minimum = low;
        ui.maximum = high;
        ui.step = .01f;
        ui.control = type == T::Float ? C::Slider : C::Automatic;
        if (ok)
            ok = ConfigureParameter(id, ui, error);
        return id;
    };
    const auto number = [&](const char* name, float value, float low, float high,
                            const char* description) {
        return parameter(T::Float, name, {value, 0, 0, 0}, low, high, description);
    };
    const auto code = [&](const char* name, std::vector<FunctionPin> pins, V type,
                          const std::string& body) {
        const int id = node(T::CustomHLSL, name);
        if (ok)
            ok = ConfigureCustomHLSL(id, pins, type, body, "", error);
        return id;
    };
    const auto uvPin = []() { return FunctionPin{"UV", "画面UV", V::Vector2}; };
    const auto colorPin = []() { return FunctionPin{"Color", "画面の色", V::Vector4}; };
    const int uv = node(T::ScreenUV, "画面UV"), image = node(T::SceneColor, "元の画面");
    wire(uv, image, "A");
    int result = image;
    if (preset == Preset::CRT) {
        const int curve = number("画面の湾曲", .12f, 0, .5f, "ブラウン管の丸み。0で湾曲しません。"),
                  lines = number("走査線の本数", 360, 32, 1080,
                                 "横方向の走査線。画面解像度の半分までに自動制限します。"),
                  scan = number("走査線の強さ", .2f, 0, 1, "走査線の暗さ。0で走査線を消します。"),
                  mask = number("RGBマスク", .12f, 0, 1, "縦方向のRGB蛍光体マスクの強さ。"),
                  vignette = number("周辺の暗さ", .35f, 0, 1, "画面の端を暗くします。"),
                  noise = number("ノイズ", .015f, 0, .2f,
                                 "時間で変化する微細なノイズ。0で停止します。"),
                  flicker =
                      number("ちらつき", .015f, 0, .15f, "画面全体の明るさの揺れ。0で停止します。"),
                  speed = number("演出速度", 1, 0, 3, "ノイズとちらつきの速さ。0で止めます。"),
                  brightness = number("明るさ", 1, 0, 2, "CRT加工後の明るさ。"),
                  tint = parameter(T::Color, "蛍光体の色", {.96f, 1, .96f, 1}, 0, 1,
                                   "白なら元の色を保ちます。", "色");
        const int warped =
            code("ブラウン管のUV", {uvPin(), {"Curve", "湾曲", V::Float}}, V::Vector2,
                 "float2 p=UV*2-1;\nreturn (p*(1+Curve*dot(p,p)))*.5+.5;");
        wire(uv, warped, "UV");
        wire(curve, warped, "Curve");
        const int sample = node(T::SceneColor, "湾曲した画面を読む");
        wire(warped, sample, "A");
        const int time = node(T::Time, "ゲーム時間");
        const int raster = code("走査線とRGBマスク",
                                {uvPin(),
                                 colorPin(),
                                 {"Lines", "線の本数", V::Float},
                                 {"Scan", "走査線", V::Float},
                                 {"Mask", "RGBマスク", V::Float}},
                                V::Vector4,
                                R"(float2 size=max(gGraphFrameSize.xy,1);
float scan=1-Scan*(.5+.5*sin(UV.y*min(Lines,size.y*.5)*6.2831853));
float stripe=fmod(floor(UV.x*size.x),3);
float3 phosphor=float3(stripe<.5,abs(stripe-1)<.5,stripe>1.5);
return float4(Color.rgb*scan*lerp(float3(1,1,1),phosphor,Mask),Color.a);)");
        wire(uv, raster, "UV");
        wire(sample, raster, "Color");
        wire(lines, raster, "Lines");
        wire(scan, raster, "Scan");
        wire(mask, raster, "Mask");
        const int grain = code("ちらつきとノイズ",
                               {uvPin(),
                                colorPin(),
                                {"Noise", "ノイズ", V::Float},
                                {"Flicker", "ちらつき", V::Float},
                                {"Speed", "速度", V::Float},
                                {"Time", "時間", V::Float}},
                               V::Vector4,
                               R"(float t=Time*Speed;
float3 rgb=Color.rgb*(1+Flicker*sin(t*60));
rgb+=(GraphHash(floor(UV*max(gGraphFrameSize.xy,1))+floor(t*60))-.5)*Noise;
return float4(max(rgb,0),Color.a);)");
        wire(uv, grain, "UV");
        wire(raster, grain, "Color");
        wire(noise, grain, "Noise");
        wire(flicker, grain, "Flicker");
        wire(speed, grain, "Speed");
        wire(time, grain, "Time");
        result = code("蛍光体の色と画面の端",
                      {uvPin(),
                       {"Warped", "湾曲後のUV", V::Vector2},
                       colorPin(),
                       {"Vignette", "周辺減光", V::Float},
                       {"Brightness", "明るさ", V::Float},
                       {"Tint", "蛍光体の色", V::Vector4}},
                      V::Vector4,
                      R"(float2 p=UV*2-1;
float inside=all(Warped>=0)&&all(Warped<=1)?1:0;
float3 rgb=Color.rgb*(1-Vignette*saturate(dot(p,p)*.5))*Tint.rgb*Brightness;
return float4(rgb*inside,Color.a);)");
        wire(uv, result, "UV");
        wire(warped, result, "Warped");
        wire(grain, result, "Color");
        wire(vignette, result, "Vignette");
        wire(brightness, result, "Brightness");
        wire(tint, result, "Tint");
    } else if (preset == Preset::LensDistortion) {
        const int amount = number("レンズの歪み", .18f, -.45f, .6f,
                                  "正数は樽型、負数は糸巻き型の見え方になります。0で無効です。"),
                  zoom = number("ズーム", 1, .5f, 2,
                                "1が標準。大きくすると画面を拡大し、歪みの端を隠せます。"),
                  center = parameter(T::Vector2, "レンズの中心", {.5f, .5f, 0, 0}, 0, 1,
                                     "画面の中央はX=0.5、Y=0.5です。", "配置");
        const int warp = code("レンズのUV",
                              {uvPin(),
                               {"Amount", "歪み", V::Float},
                               {"Zoom", "ズーム", V::Float},
                               {"Center", "中心", V::Vector2}},
                              V::Vector2,
                              R"(float aspect=max(gGraphFrameSize.x,1)/max(gGraphFrameSize.y,1);
float2 p=(UV-Center)/max(Zoom,.1);
float2 radial=p*float2(aspect,1);
float r2=dot(radial,radial)*4;
float factor=Amount>=0?1+Amount*r2:rsqrt(1-Amount*r2*2);
return Center+p*factor;)");
        wire(uv, warp, "UV");
        wire(amount, warp, "Amount");
        wire(zoom, warp, "Zoom");
        wire(center, warp, "Center");
        const int sample = node(T::SceneColor, "レンズ越しの画面");
        wire(warp, sample, "A");
        result =
            code("画面外を黒くする", {{"Warped", "歪み後のUV", V::Vector2}, colorPin()}, V::Vector4,
                 "return float4(Color.rgb*(all(Warped>=0)&&all(Warped<=1)?1:0),Color.a);");
        wire(warp, result, "Warped");
        wire(sample, result, "Color");
    } else if (preset == Preset::ChromaticAberration) {
        const int amount = number("色ずれ（ピクセル）", 3, 0, 24,
                                  "中心から離れるほどRGBをずらします。0で元の画面です。"),
                  center = parameter(T::Vector2, "色ずれの中心", {.5f, .5f, 0, 0}, 0, 1,
                                     "色ずれが最も少ない位置。", "配置");
        result = code(
            "RGBを分けて読む",
            {uvPin(), colorPin(), {"Amount", "ずれ幅", V::Float}, {"Center", "中心", V::Vector2}},
            V::Vector4,
            R"(float2 shift=(UV-Center)*2*Amount/max(gGraphFrameSize.xy,1);
float r=gTexture.SampleLevel(gSampler,GraphSceneUV(UV+shift,gGraphFrameSize),0).r;
float b=gTexture.SampleLevel(gSampler,GraphSceneUV(UV-shift,gGraphFrameSize),0).b;
return float4(r,Color.g,b,Color.a);)");
        wire(uv, result, "UV");
        wire(image, result, "Color");
        wire(amount, result, "Amount");
        wire(center, result, "Center");
    } else if (preset == Preset::Vignette) {
        const int amount = number("周辺減光の強さ", .65f, 0, 1,
                                  "周辺を指定した色へ近づけます。0で無効です。"),
                  radius = number("内側の半径", .4f, 0, 1.5f,
                                  "加工を開始する位置。大きいほど中心部分を広く保ちます。"),
                  softness =
                      number("境界の柔らかさ", .65f, .01f, 1.5f, "中心から周辺へなじませる幅。"),
                  tint = parameter(T::Color, "周辺の色", {0, 0, 0, 1}, 0, 1,
                                   "黒で減光、赤などにすると被弾演出にも使えます。", "色");
        result = code("画面の周辺を着色",
                      {uvPin(),
                       colorPin(),
                       {"Amount", "強さ", V::Float},
                       {"Radius", "半径", V::Float},
                       {"Softness", "柔らかさ", V::Float},
                       {"Tint", "色", V::Vector4}},
                      V::Vector4,
                      R"(float aspect=max(gGraphFrameSize.x,1)/max(gGraphFrameSize.y,1);
float distance=length((UV-.5)*2*float2(aspect,1));
float mask=smoothstep(Radius,Radius+max(Softness,.001),distance)*Amount;
return float4(lerp(Color.rgb,Tint.rgb,saturate(mask)),Color.a);)");
        wire(uv, result, "UV");
        wire(image, result, "Color");
        wire(amount, result, "Amount");
        wire(radius, result, "Radius");
        wire(softness, result, "Softness");
        wire(tint, result, "Tint");
    } else if (preset == Preset::FilmGrain) {
        const int amount =
                      number("粒子の強さ", .07f, 0, .4f, "画面へ足す粒子の明るさ。0で無効です。"),
                  size = number("粒子サイズ", 1, 1, 8, "粒子1個のピクセル幅。解像度に追従します。"),
                  rate =
                      number("粒子の更新速度", 24, 0, 60, "1秒間の変化回数。0で粒子を固定します。"),
                  colored = number("カラー粒子", 0, 0, 1, "OFFはモノクロ、ONはRGB別の粒子です。");
        auto ui = FindNode(colored)->presentation;
        ui.control = C::Toggle;
        if (ok)
            ok = ConfigureParameter(colored, ui, error);
        const int time = node(T::Time, "ゲーム時間");
        result = code("画面へ粒子を重ねる",
                      {uvPin(),
                       colorPin(),
                       {"Amount", "強さ", V::Float},
                       {"Size", "粒子サイズ", V::Float},
                       {"Rate", "更新速度", V::Float},
                       {"Colored", "カラー粒子", V::Float},
                       {"Time", "時間", V::Float}},
                      V::Vector4,
                      R"(float2 p=floor(UV*max(gGraphFrameSize.xy,1)/max(Size,1));
float tick=floor(Time*max(Rate,0));
float n=GraphHash(p+float2(tick*1.31,tick*.73));
float3 noise=float3(n,GraphHash(p+float2(17+tick*.37,51+tick*1.13)),GraphHash(p+float2(73+tick*.83,29+tick*.47)));
noise=lerp(n.xxx,noise,step(.5,Colored))-.5;
return float4(max(Color.rgb+noise*Amount,0),Color.a);)");
        wire(uv, result, "UV");
        wire(image, result, "Color");
        wire(amount, result, "Amount");
        wire(size, result, "Size");
        wire(rate, result, "Rate");
        wire(colored, result, "Colored");
        wire(time, result, "Time");
    } else if (preset == Preset::Pixelate) {
        const int size = number("ブロックサイズ", 6, 1, 64,
                                "1ブロックのピクセル幅。1で元の解像度に戻します。"),
                  amount = number("ピクセル化の強さ", 1, 0, 1,
                                  "0で元の画面、1でピクセル化した画面です。");
        const int mosaic =
            code("ピクセル化したUV", {uvPin(), {"Size", "ブロックサイズ", V::Float}}, V::Vector2,
                 R"(float2 screen=max(gGraphFrameSize.xy,1);
float block=max(round(Size),1);
return (floor(UV*screen/block)+.5)*block/screen;)");
        wire(uv, mosaic, "UV");
        wire(size, mosaic, "Size");
        const int sample = node(T::SceneColor, "粗い画面を読む");
        wire(mosaic, sample, "A");
        result = node(T::Lerp, "元の画面と混ぜる");
        wire(image, result, "A");
        wire(sample, result, "B");
        wire(amount, result, "T");
    } else if (preset == Preset::HeatHaze) {
        const int amount =
                      number("揺れ幅（ピクセル）", 3, 0, 32, "波による画面のずれ幅。0で無効です。"),
                  frequency = number("波の細かさ", 24, 1, 80,
                                     "波の密度。小さくすると大きなうねりになります。"),
                  speed = number("波の速度", 1.5f, 0, 6, "波の速さ。0で揺れを止めます。");
        const int time = node(T::Time, "ゲーム時間");
        const int warp = code("熱気・水中のUV",
                              {uvPin(),
                               {"Amount", "揺れ幅", V::Float},
                               {"Frequency", "密度", V::Float},
                               {"Speed", "速度", V::Float},
                               {"Time", "時間", V::Float}},
                              V::Vector2,
                              R"(float t=Time*Speed;
float2 wave=float2(sin(UV.y*Frequency+t*2),cos(UV.x*Frequency*.73-t*1.7));
return UV+wave*Amount/max(gGraphFrameSize.xy,1);)");
        wire(uv, warp, "UV");
        wire(amount, warp, "Amount");
        wire(frequency, warp, "Frequency");
        wire(speed, warp, "Speed");
        wire(time, warp, "Time");
        result = node(T::SceneColor, "揺れる画面を読む");
        wire(warp, result, "A");
    } else if (preset == Preset::RadialBlur) {
        const int amount = number("ブラーの強さ", .08f, 0, .35f,
                                  "中心から放射状にぼかす幅。0で無効です。"),
                  center = parameter(T::Vector2, "ブラーの中心", {.5f, .5f, 0, 0}, 0, 1,
                                     "集中線やダッシュ演出の中心位置。", "配置");
        result = code(
            "放射状に8回読む",
            {uvPin(), colorPin(), {"Amount", "強さ", V::Float}, {"Center", "中心", V::Vector2}},
            V::Vector4,
            R"(float4 sum=Color;
float2 direction=(UV-Center)*Amount;
[unroll] for(int i=1;i<8;++i){
    float2 sampleUV=UV-direction*(i/7.0);
    sum+=gTexture.SampleLevel(gSampler,GraphSceneUV(sampleUV,gGraphFrameSize),0);
}
return float4(sum.rgb/8,Color.a);)");
        wire(uv, result, "UV");
        wire(image, result, "Color");
        wire(amount, result, "Amount");
        wire(center, result, "Center");
    }
    if (preset != Preset::Pixelate) {
        const int strength =
                      number("効果の強さ", 1, 0, 1, "0で元の画面、1で演出を完全に反映します。"),
                  mix = node(T::Lerp, "元の画面と混ぜる");
        wire(image, mix, "A");
        wire(result, mix, "B");
        wire(strength, mix, "T");
        result = mix;
    }
    wire(result, out.id, "Color");
    if (!ok) {
        Restore(before);
        undo_ = history;
        redo_ = redo;
        status_ = error;
        return;
    }
    CaptureParameterDefaults();
    selection_.clear();
    Arrange();
    selection_ = {out.id};
    undo_ = history;
    redo_ = redo;
    Record(before);
    showPresets_ = false;
    previewChannel_ = PreviewChannel::Final;
    status_ =
        "画面効果の作例を作成しました。かんたん設定で調整し、「保存して適用」で描画機能へ登録できます。1回のUndoで戻せます。";
}
