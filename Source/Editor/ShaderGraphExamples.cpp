#include "ShaderGraphEditor.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <cctype>
void ShaderGraphEditor::CreateExample(int example) {
    if (example < 0 || example > 9)
        return;
    EndEdit();
    const auto before = Capture();
    const auto history = undo_;
    const auto redo = redo_;
    nodes_.clear();
    comments_.clear();
    selectedComments_.clear();
    selection_.clear();
    nextNodeId_ = 1;
    settings_ = {};
    settings_.domain = example == 2 ? Domain::PostProcess : Domain::PBR;
    settings_.blend = Blend::Opaque;
    Node output;
    output.id = nextNodeId_++;
    output.type = example == 2 ? NodeType::PostOutput : NodeType::Surface;
    if (example == 5 || example == 6) {
        settings_.domain = Domain::Unlit;
        output.type = NodeType::Output;
    }
    if (example == 5) {
        settings_.blend = Blend::Transparent;
        settings_.depthWrite = false;
    }
    // 爆発の火球は加算、煙は半透明。どちらもライティングしない。破片は不透明のPBR。
    if (example == 7 || example == 8) {
        settings_.domain = Domain::Unlit;
        settings_.blend = example == 7 ? Blend::Additive : Blend::Transparent;
        settings_.depthWrite = false;
        output.type = NodeType::Output;
    }
    output.name = example == 2 ? "画面出力" : "表面";
    output.propertyId = TeamWorkspace::NewIdentity();
    nodes_.push_back(output);
    const auto add = [&](NodeType type, const char* name,
                         std::array<float, 4> value = std::array<float, 4>{1, 1, 1, 1}) {
        const int id = AddNode(type);
        RenameNode(id, name);
        SetValue(id, value);
        return id;
    };
    const auto wire = [&](int from, int to, const char* input, const char* pin = "Value") {
        std::string error;
        Connect(from, pin, to, input, error);
    };
    if (example >= 7) {
        BuildExplosionExample(example, output.id);
    } else if (example == 3) {
        const int fresnel = add(NodeType::Fresnel, "輪郭の強さ"),
                  color = add(NodeType::Vector3, "リムの色", {.1f, .5f, 1, 0}),
                  multiply = add(NodeType::Multiply, "発光する縁"),
                  base = add(NodeType::Color, "表面の色", {.025f, .04f, .08f, 1}),
                  power = add(NodeType::Float, "輪郭の絞り込み", {5, 0, 0, 0}),
                  strength = add(NodeType::Float, "輪郭の発光強度", {1, 0, 0, 0}),
                  emission = add(NodeType::Multiply, "発光量を調整");
        wire(fresnel, multiply, "A");
        wire(color, multiply, "B");
        wire(base, output.id, "BaseColor");
        wire(power, fresnel, "Power");
        wire(multiply, emission, "A");
        wire(strength, emission, "B");
        wire(emission, output.id, "Emission");
    } else if (example == 4) {
        const int image = add(NodeType::TextureReference, "地形の画像"),
                  projection = add(NodeType::Triplanar, "3方向から投影"),
                  scale = add(NodeType::Float, "模様の倍率", {2, 0, 0, 0}),
                  tint = add(NodeType::Color, "地形の色"),
                  colored = add(NodeType::Multiply, "地形を着色");
        wire(image, projection, "Texture");
        wire(scale, projection, "Scale");
        wire(projection, colored, "A");
        wire(tint, colored, "B");
        wire(colored, output.id, "BaseColor");
    } else if (example == 5) {
        const int screen = add(NodeType::ScreenUV, "画面UV"),
                  offset = add(NodeType::Vector2, "屈折のずれ", {.02f, .01f, 0, 0}),
                  uv = add(NodeType::Add, "背景をずらす"),
                  scene = add(NodeType::SceneColor, "不透明物の背景"),
                  tint = add(NodeType::Color, "ガラスの色", {.75f, .9f, 1, 1}),
                  multiply = add(NodeType::Multiply, "背景を着色");
        wire(screen, uv, "A");
        wire(offset, uv, "B");
        wire(uv, scene, "A");
        wire(scene, multiply, "A");
        wire(tint, multiply, "B");
        wire(multiply, output.id, "Color");
    } else if (example == 6) {
        const int normal = add(NodeType::Normal, "表面の法線"),
                  code = add(NodeType::CustomHLSL, "HLSLでトゥーン階調");
        std::string error;
        ConfigureCustomHLSL(
            code, {{"N", "法線", ValueType::Vector3, Space::World}}, ValueType::Vector4,
            "float light=saturate(dot(normalize(N),normalize(float3(.3,.8,-.5))));\nfloat band=floor(light*4)/4;\nreturn float4(float3(.2,.5,.9)*(.15+band),1);",
            "", error);
        wire(normal, code, "N");
        wire(code, output.id, "Color");
    } else if (example == 2) {
        const int screen = add(NodeType::SceneColor, "画面の色"),
                  tint = add(NodeType::Color, "画面の色調", {.85f, .95f, 1, 1}),
                  multiply = add(NodeType::Multiply, "色を掛ける");
        wire(screen, multiply, "A");
        wire(tint, multiply, "B");
        wire(multiply, output.id, "Color");
    } else {
        const int time = add(NodeType::Time, "時間"),
                  speed = add(NodeType::Vector2, "流れの速度", {.12f, .04f, 0, 0}),
                  offset = add(NodeType::Multiply, "時間でUVを動かす"),
                  uv = add(NodeType::UVTransform, "流れるUV");
        wire(time, offset, "A");
        wire(speed, offset, "B");
        wire(offset, uv, "Offset");
        const int image = add(NodeType::TextureReference, "水のカラー画像"),
                  detail = add(NodeType::TextureReference, "ノイズ画像"),
                  sample = add(NodeType::TextureSample, "カラーを読む"),
                  sampleDetail = add(NodeType::TextureSample, "ノイズ画像を読む"),
                  noise = add(NodeType::Noise, "連続ノイズ");
        SetTexture(detail, "", false);
        wire(image, sample, "Texture");
        wire(detail, sampleDetail, "Texture");
        wire(uv, sample, "UV");
        wire(uv, sampleDetail, "UV");
        wire(uv, noise, "A");
        const int modulation = add(NodeType::Multiply, "画像とノイズ"),
                  color = add(NodeType::Color, "水の色", {.08f, .35f, .65f, 1}),
                  tint = add(NodeType::Multiply, "カラーを調整"),
                  mix = add(NodeType::Lerp, "模様を混ぜる"),
                  amount = add(NodeType::Float, "模様の割合", {.35f, 0, 0, 0}),
                  roughness = add(NodeType::Float, "粗さ", {.2f, 0, 0, 0});
        wire(sampleDetail, modulation, "A");
        wire(noise, modulation, "B");
        wire(sample, tint, "A");
        wire(color, tint, "B");
        wire(tint, mix, "A");
        wire(modulation, mix, "B");
        wire(amount, mix, "T");
        wire(mix, output.id, "BaseColor");
        wire(roughness, output.id, "Roughness");
        if (example == 1) {
            const int position = add(NodeType::ObjectPosition, "ローカル位置"),
                      split = add(NodeType::Split, "Xを取り出す"),
                      phase = add(NodeType::Add, "波の位相"), sine = add(NodeType::Sine, "波"),
                      amplitude = add(NodeType::Vector3, "波の高さ", {0, .2f, 0, 0}),
                      displacement = add(NodeType::Multiply, "変位"),
                      vertex = add(NodeType::VertexOutput, "頂点の波");
            wire(position, split, "A");
            wire(split, phase, "A", "X");
            wire(time, phase, "B");
            wire(phase, sine, "A");
            wire(sine, displacement, "A");
            wire(amplitude, displacement, "B");
            wire(displacement, vertex, "Offset");
        }
    }
    UpgradeBuiltinToon();
    UpgradeBuiltinGlass();
    ExposeExampleParameters();
    CaptureParameterDefaults();
    selection_.clear();
    Arrange();
    selection_ = {output.id};
    undo_ = history;
    redo_ = redo;
    Record(before);
    status_ =
        "作例を作成しました。画像参照にアセットをドロップして調整できます。1回のUndoで戻せます。";
}

bool ShaderGraphEditor::UpgradeBuiltinToon() {
    if (settings_.domain != Domain::Unlit && settings_.domain != Domain::PBR)
        return false;
    const auto compact = [](std::string text) {
        std::erase_if(text, [](unsigned char c) { return std::isspace(c) != 0; });
        return text;
    };
    const auto oldBody = compact(
        "float light=saturate(dot(normalize(N),normalize(float3(.3,.8,-.5))));\nfloat band=floor(light*4)/4;\nreturn float4(float3(.2,.5,.9)*(.15+band),1);");
    std::vector<int> targets;
    for (const auto& n : nodes_)
        if (n.type == NodeType::CustomHLSL && n.includePath.empty() &&
            n.resultType == ValueType::Vector4 && n.resultSpace == Space::Generic &&
            n.functionInputs.size() == 1 && n.functionInputs[0].name == "N" &&
            n.functionInputs[0].type == ValueType::Vector3 && compact(n.hlslCode) == oldBody)
            targets.push_back(n.id);
    bool upgraded = false;
    for (int id : targets) {
        const auto numeric = std::count_if(nodes_.begin(), nodes_.end(), [](const auto& n) {
            return IsParameter(n.type) && n.type != NodeType::TextureReference;
        });
        const auto images = std::count_if(nodes_.begin(), nodes_.end(), [](const auto& n) {
            return n.type == NodeType::TextureReference;
        });
        if (nodes_.size() + 7 > 512 || nextNodeId_ + 7 >= 1000000 || numeric + 5 > 16 ||
            images + 1 > 8)
            continue;
        const auto original = *FindNode(id);
        std::vector<int> added;
        const auto parameter = [&](NodeType type, const char* key, const char* name,
                                   std::array<float, 4> value, const char* category,
                                   const char* description, float low = 0, float high = 0) {
            Node n;
            n.id = nextNodeId_++;
            n.type = type;
            n.name = name;
            n.legacyName = name;
            n.propertyId = (original.propertyId.size() > 36
                                ? VisualScriptAuthoring::TextRevision(original.propertyId)
                                : original.propertyId) +
                           ".simple." + key;
            while (std::any_of(nodes_.begin(), nodes_.end(),
                               [&](const auto& old) { return old.propertyId == n.propertyId; }))
                n.propertyId += "_";
            n.x = std::clamp(original.x - 288, -1e6f, 1e6f);
            n.y = std::clamp(original.y + 192.f * static_cast<float>(added.size()), -1e6f, 1e6f);
            n.value = value;
            auto& ui = n.presentation;
            ui.exposed = true;
            ui.displayName = name;
            ui.category = category;
            ui.description = description;
            ui.defaultValue = value;
            ui.defaultsCaptured = true;
            ui.step = .01f;
            if (low < high) {
                ui.range = true;
                ui.minimum = low;
                ui.maximum = high;
                ui.control = ShaderParameterPresentation::Control::Slider;
            }
            const int fresh = n.id;
            nodes_.push_back(n);
            added.push_back(fresh);
            return fresh;
        };
        const int base = parameter(NodeType::Color, "base", "ベースの色", {.2f, .5f, .9f, 1}, "色",
                                   "光が当たる面の色です。"),
                  shadow = parameter(NodeType::Color, "shadow", "影の色", {.03f, .075f, .135f, 1},
                                     "色", "暗い面の色です。Aで影色の明るさを調整します。"),
                  steps = parameter(NodeType::Float, "steps", "階調数", {4, 0, 0, 0}, "トゥーン",
                                    "明暗を何段階に分けるか。小数部分は切り捨てます。", 1, 16),
                  brightness = parameter(NodeType::Float, "brightness", "明るさ", {1, 0, 0, 0},
                                         "トゥーン", "色全体の明るさです。", 0, 5),
                  light = parameter(
                      NodeType::Vector3, "light", "光の方向", {.3f, .8f, -.5f, 0}, "照明",
                      "トゥーンの明暗に使う固定方向です。シーンのライト設定とは独立しています。"),
                  texture =
                      parameter(NodeType::TextureReference, "texture", "カラー画像", {1, 1, 1, 1},
                                "画像", "色へ掛ける画像。未指定なら白として扱います。");
        Node sample;
        sample.id = nextNodeId_++;
        sample.type = NodeType::TextureSample;
        sample.name = "トゥーンの画像を読む";
        sample.propertyId = (original.propertyId.size() > 36
                                 ? VisualScriptAuthoring::TextRevision(original.propertyId)
                                 : original.propertyId) +
                            ".simple.sample";
        while (std::any_of(nodes_.begin(), nodes_.end(),
                           [&](const auto& old) { return old.propertyId == sample.propertyId; }))
            sample.propertyId += "_";
        sample.x = std::clamp(original.x - 288, -1e6f, 1e6f);
        sample.y = std::clamp(original.y + 1152, -1e6f, 1e6f);
        sample.connections["Texture"] = {texture, "Value"};
        sample.inputA = texture;
        const int image = sample.id;
        nodes_.push_back(sample);
        added.push_back(image);
        auto* code = const_cast<Node*>(FindNode(id));
        code->functionInputs = {original.functionInputs[0],
                                {"BaseColor", "ベースの色", ValueType::Vector4},
                                {"ShadowColor", "影の色", ValueType::Vector4},
                                {"Steps", "階調数", ValueType::Float},
                                {"Brightness", "明るさ", ValueType::Float},
                                {"LightDirection", "光の方向", ValueType::Vector3},
                                {"TextureColor", "画像の色", ValueType::Vector4}};
        code->hlslCode =
            "float light=saturate(dot(GraphSafeNormal(N),GraphSafeNormal(LightDirection)));\nfloat steps=max(1.0,floor(Steps));\nfloat band=floor(light*steps)/steps;\nreturn float4((ShadowColor.rgb*ShadowColor.a+BaseColor.rgb*band)*TextureColor.rgb*max(Brightness,0.0),BaseColor.a*TextureColor.a);";
        code->connections["BaseColor"] = {base, "Value"};
        code->connections["ShadowColor"] = {shadow, "Value"};
        code->connections["Steps"] = {steps, "Value"};
        code->connections["Brightness"] = {brightness, "Value"};
        code->connections["LightDirection"] = {light, "Value"};
        code->connections["TextureColor"] = {image, "Value"};
        code->inputB = base;
        code->inputC = shadow;
        for (auto& f : comments_)
            if (f.moveMembers && f.members.contains(id))
                f.members.insert(added.begin(), added.end());
        upgraded = true;
    }
    return upgraded;
}

bool ShaderGraphEditor::UpgradeBuiltinGlass() {
    // Upgrade only the complete seven-node stock graph. Custom lighting, alpha and
    // downstream processing must not be replaced by opening an existing document.
    if (settings_.domain != Domain::Unlit || settings_.blend != Blend::Transparent ||
        nodes_.size() != 7 || nextNodeId_ + 12 >= 1000000)
        return false;
    const auto stock = [&](NodeType type, const char* name) -> const Node* {
        const auto i = std::find_if(nodes_.begin(), nodes_.end(), [&](const auto& n) {
            return n.type == type && n.name == name;
        });
        return i == nodes_.end() ? nullptr : &*i;
    };
    const auto* out = stock(NodeType::Output, "表面");
    const auto* screen = stock(NodeType::ScreenUV, "画面UV");
    const auto* offset = stock(NodeType::Vector2, "屈折のずれ");
    const auto* warp = stock(NodeType::Add, "背景をずらす");
    const auto* green = stock(NodeType::SceneColor, "不透明物の背景");
    const auto* tint = stock(NodeType::Color, "ガラスの色");
    const auto* multiply = stock(NodeType::Multiply, "背景を着色");
    if (!out || !screen || !offset || !warp || !green || !tint || !multiply)
        return false;
    const auto linked = [](const Node& n, const char* pin, int source) {
        const auto i = n.connections.find(pin);
        return i != n.connections.end() && i->second.nodeId == source && i->second.pin == "Value";
    };
    if (out->connections.size() != 1 || !linked(*out, "Color", multiply->id) ||
        warp->connections.size() != 2 || !linked(*warp, "A", screen->id) ||
        !linked(*warp, "B", offset->id) || green->connections.size() != 1 ||
        !linked(*green, "A", warp->id) || multiply->connections.size() != 2 ||
        !linked(*multiply, "A", green->id) || !linked(*multiply, "B", tint->id) ||
        !screen->connections.empty() || !offset->connections.empty() || !tint->connections.empty())
        return false;
    const int screenId = screen->id, offsetId = offset->id, warpId = warp->id, greenId = green->id,
              tintId = tint->id, multiplyId = multiply->id;
    const auto anchor = *warp;
    const auto prefix = anchor.propertyId.size() > 36
                            ? VisualScriptAuthoring::TextRevision(anchor.propertyId)
                            : anchor.propertyId;
    std::vector<int> added;
    const auto node = [&](NodeType type, const char* key, const char* name) {
        Node n;
        n.id = nextNodeId_++;
        n.type = type;
        n.name = n.legacyName = name;
        n.propertyId = prefix + ".glass." + key;
        while (std::any_of(nodes_.begin(), nodes_.end(),
                           [&](const auto& old) { return old.propertyId == n.propertyId; }))
            n.propertyId += "_";
        n.x = std::clamp(anchor.x - 288, -1e6f, 1e6f);
        n.y = std::clamp(anchor.y + 192.f * static_cast<float>(added.size()), -1e6f, 1e6f);
        nodes_.push_back(n);
        added.push_back(n.id);
        return n.id;
    };
    const auto mutableNode = [&](int id) { return const_cast<Node*>(FindNode(id)); };
    const auto expose = [&](int id, const char* category, const char* description, float low,
                            float high, float step) {
        auto& n = *mutableNode(id);
        auto& ui = n.presentation;
        ui.exposed = true;
        ui.displayName = n.name;
        ui.category = category;
        ui.description = description;
        ui.step = step;
        ui.range = low < high;
        ui.minimum = low;
        ui.maximum = high;
        ui.control = ui.range ? ShaderParameterPresentation::Control::Slider
                              : ShaderParameterPresentation::Control::Automatic;
        if (!ui.defaultsCaptured) {
            ui.defaultValue = n.value;
            ui.defaultsCaptured = true;
        }
    };
    const auto number = [&](const char* key, const char* name, float value, float low, float high,
                            float step, const char* description) {
        const int id = node(NodeType::Float, key, name);
        mutableNode(id)->value = {value, 0, 0, 0};
        expose(id, "ガラス", description, low, high, step);
        return id;
    };
    const int normal = node(NodeType::Normal, "normal", "ガラス面の法線"),
              view = node(NodeType::ViewDirection, "view", "視線の方向"),
              local = node(NodeType::UV, "uv", "ガラスのUV"),
              strength = number("distortion", "UVの歪み", .015f, 0, .1f, .0001f,
                                "面の向きとUVの凹凸で背景を歪めます。0で歪みを止めます。"),
              scale = number("scale", "歪みの細かさ", 5, .1f, 30, .1f,
                             "UVに沿った歪み模様の細かさです。"),
              chroma = number("chroma", "色収差（ピクセル）", 3, 0, 24, .1f,
                              "RGBを別々の位置から読みます。0で色ずれを消します。"),
              opacity = number("opacity", "不透明度", .55f, 0, 1, .01f,
                               "0で透明、1でガラスの背景加工を完全に反映。ガラス色のAも掛けます。"),
              redUV = node(NodeType::CustomHLSL, "redUV", "赤の屈折UV"),
              blueUV = node(NodeType::CustomHLSL, "blueUV", "青の屈折UV"),
              red = node(NodeType::SceneColor, "red", "赤の背景を読む"),
              blue = node(NodeType::SceneColor, "blue", "青の背景を読む"),
              combine = node(NodeType::CustomHLSL, "combine", "色収差と半透明");
    auto* distorted = mutableNode(warpId);
    distorted->type = NodeType::CustomHLSL;
    distorted->name = "ガラスで背景UVを歪める";
    distorted->resultType = ValueType::Vector2;
    distorted->functionInputs = {{"UV", "画面UV", ValueType::Vector2},
                                 {"Offset", "屈折のずれ", ValueType::Vector2},
                                 {"N", "面の法線", ValueType::Vector3, Space::World},
                                 {"V", "視線", ValueType::Vector3, Space::World},
                                 {"LocalUV", "ガラスUV", ValueType::Vector2},
                                 {"Strength", "歪み", ValueType::Float},
                                 {"Scale", "細かさ", ValueType::Float}};
    distorted->hlslCode = R"(float3 v=GraphSafeNormal(V),n=GraphSafeNormal(N);
float3 up=abs(v.y)>.99?float3(0,0,1):float3(0,1,0);
float3 right=GraphSafeNormal(cross(up,v));
float3 cameraUp=GraphSafeNormal(cross(v,right));
float2 bend=float2(dot(n,right),-dot(n,cameraUp));
float2 ripple=sin(LocalUV.yx*max(Scale,.1)*6.2831853)*.35;
return UV+Offset+(bend+ripple)*Strength;)";
    distorted->connections = {{"UV", {screenId, "Value"}},   {"Offset", {offsetId, "Value"}},
                              {"N", {normal, "Value"}},      {"V", {view, "Value"}},
                              {"LocalUV", {local, "Value"}}, {"Strength", {strength, "Value"}},
                              {"Scale", {scale, "Value"}}};
    distorted->inputA = screenId;
    distorted->inputB = offsetId;
    distorted->inputC = normal;
    for (int id : {redUV, blueUV}) {
        auto& n = *mutableNode(id);
        n.resultType = ValueType::Vector2;
        n.functionInputs = {{"UV", "歪み後のUV", ValueType::Vector2},
                            {"LocalUV", "ガラスUV", ValueType::Vector2},
                            {"Amount", "色収差", ValueType::Float}};
        n.hlslCode = std::string("return UV") + (id == redUV ? "+" : "-") +
                     "(LocalUV-.5)*2*Amount/max(gGraphFrameSize.xy,1);";
        n.connections = {{"UV", {warpId, "Value"}},
                         {"LocalUV", {local, "Value"}},
                         {"Amount", {chroma, "Value"}}};
        n.inputA = warpId;
        n.inputB = local;
        n.inputC = chroma;
    }
    mutableNode(red)->connections["A"] = {redUV, "Value"};
    mutableNode(red)->inputA = redUV;
    mutableNode(blue)->connections["A"] = {blueUV, "Value"};
    mutableNode(blue)->inputA = blueUV;
    auto& mixed = *mutableNode(combine);
    mixed.resultType = ValueType::Vector4;
    mixed.functionInputs = {{"R", "赤の背景", ValueType::Vector4},
                            {"G", "緑の背景", ValueType::Vector4},
                            {"B", "青の背景", ValueType::Vector4},
                            {"Opacity", "不透明度", ValueType::Float}};
    mixed.hlslCode = "return float4(R.r,G.g,B.b,saturate(Opacity));";
    mixed.connections = {{"R", {red, "Value"}},
                         {"G", {greenId, "Value"}},
                         {"B", {blue, "Value"}},
                         {"Opacity", {opacity, "Value"}}};
    mixed.inputA = red;
    mixed.inputB = greenId;
    mixed.inputC = blue;
    mutableNode(multiplyId)->connections["A"] = {combine, "Value"};
    mutableNode(multiplyId)->inputA = combine;
    expose(tintId, "色", "背景へ掛けるガラス色。Aは不透明度へ掛けます。", 0, 0, .01f);
    expose(offsetId, "ガラス", "背景をずらすUV量。XY=0で平行移動を止めます。", 0, 0, .0001f);
    for (auto& frame : comments_)
        if (frame.moveMembers && frame.members.contains(warpId))
            frame.members.insert(added.begin(), added.end());
    return true;
}

void ShaderGraphEditor::ExposeExampleParameters() {
    for (auto& n : nodes_)
        if (IsParameter(n.type)) {
            auto& ui = n.presentation;
            // UpgradeBuiltinToon already supplied semantic metadata and ranges.
            if (n.propertyId.find(".simple.") == std::string::npos &&
                n.propertyId.find(".glass.") == std::string::npos) {
                ui.exposed = true;
                ui.displayName = n.name;
                ui.description = Info(n.type).description;
                ui.category = n.type == NodeType::TextureReference ? "画像"
                              : n.type == NodeType::Color || n.name.find("色") != std::string::npos
                                  ? "色"
                                  : "質感・模様";
                if (n.type == NodeType::Float) {
                    ui.range = true;
                    ui.minimum = 0;
                    ui.maximum = (std::max)(1.f, n.value[0] * 3);
                    ui.control = ShaderParameterPresentation::Control::Slider;
                }
                if (n.name.find("粗さ") != std::string::npos ||
                    n.name.find("割合") != std::string::npos ||
                    n.name.find("金属") != std::string::npos) {
                    ui.range = true;
                    ui.minimum = 0;
                    ui.maximum = 1;
                }
                if (n.name.find("速度") != std::string::npos ||
                    n.name.find("高さ") != std::string::npos ||
                    n.name.find("ずれ") != std::string::npos) {
                    ui.category = "動き";
                    ui.step = .01f;
                }
                if (n.name == "輪郭の絞り込み") {
                    ui.category = "輪郭";
                    ui.minimum = .25f;
                    ui.maximum = 16;
                    ui.description = "大きくすると発光する縁が細くなります。";
                }
                if (n.name == "輪郭の発光強度") {
                    ui.category = "輪郭";
                    ui.minimum = 0;
                    ui.maximum = 20;
                    ui.description = "縁の発光の明るさです。0で無効になります。";
                }
                if (n.name == "地形の色")
                    ui.description = "地形の画像全体へ掛ける色です。白で元画像の色になります。";
            }
            ui.defaultValue = n.value;
            ui.defaultTexture = n.textureGuid;
            ui.defaultSrgb = n.srgb;
            ui.defaultsCaptured = true;
        }
}

// 爆発エフェクトの材質（ExplosionComponentが使う）。HLSLの関数はResources/Shaders/Includes/Explosion.hlsliにあり、
// 自作HLSLノードから呼ぶ。Heat・Opacity・Seed・Displace・Ageはゲームが毎フレーム書き換える数値。
// 7: 火球（加算）　8: 煙・キノコ雲（半透明）　9: 破片（不透明PBR）
void ShaderGraphEditor::BuildExplosionExample(int example, int outputId) {
    const char* include = "Resources/Shaders/Includes/Explosion.hlsli";
    const auto add = [&](NodeType type, const char* name,
                         std::array<float, 4> value = std::array<float, 4>{1, 1, 1, 1}) {
        const int id = AddNode(type);
        RenameNode(id, name);
        SetValue(id, value);
        return id;
    };
    const auto wire = [&](int from, int to, const char* input, const char* pin = "Value") {
        std::string error;
        Connect(from, pin, to, input, error);
    };
    const auto code = [&](const char* name, const std::vector<FunctionPin>& inputs, ValueType result,
                          const char* body, Space space = Space::Generic) {
        const int id = AddNode(NodeType::CustomHLSL);
        RenameNode(id, name);
        std::string error;
        ConfigureCustomHLSL(id, inputs, result, body, include, error, space);
        return id;
    };
    using V = ValueType;
    using S = Space;
    const bool fire = example == 7;

    // ゲームから変える数値。名前の英字部分が材質のパラメーター名になる。
    const int tint = add(NodeType::Color, "Tint 色",
                         fire           ? std::array<float, 4>{1, .92f, .82f, 1}
                         : example == 8 ? std::array<float, 4>{.4f, .34f, .3f, 1}
                                        : std::array<float, 4>{.32f, .29f, .27f, 1});
    const int heat = add(NodeType::Float, "Heat 熱さ", {1, 0, 0, 0});
    const int seed = add(NodeType::Float, "Seed 模様のずれ", {0, 0, 0, 0});
    const int position = add(NodeType::ObjectPosition, "ローカル位置");

    if (example == 9) {
        // 破片：岩の色をPBRで照らし、熱いうちはひびが溶岩のように光る。
        const int grain = code("岩の模様", {{"P", "ローカル位置", V::Vector3, S::Object}, {"Seed", "模様のずれ", V::Float}},
                               V::Float, "return ExplosionFbm(P * 3.0 + Seed * 5.7);");
        const int color = code("岩の色", {{"Tint", "色", V::Vector4}, {"Grain", "模様", V::Float}}, V::Vector4,
                               "return float4(Tint.rgb * (0.55 + 0.45 * Grain), 1.0);");
        const int crack = code("溶岩のひび",
                               {{"P", "ローカル位置", V::Vector3, S::Object}, {"Seed", "模様のずれ", V::Float},
                                {"Heat", "熱さ", V::Float}},
                               V::Vector3,
                               "float3 p = P * 3.0 + Seed * 5.7;\n"
                               "float crack = 1.0 - saturate(abs(ExplosionFbm(p * 1.7) - 0.5) * 9.0);\n"
                               "return ExplosionFireColor(0.45 + 0.55 * Heat) * (crack * 0.8 + 0.25) * Heat * 6.0;");
        const int roughness = add(NodeType::Float, "粗さ", {.9f, 0, 0, 0});
        wire(position, grain, "P");
        wire(seed, grain, "Seed");
        wire(tint, color, "Tint");
        wire(grain, color, "Grain");
        wire(position, crack, "P");
        wire(seed, crack, "Seed");
        wire(heat, crack, "Heat");
        wire(color, outputId, "BaseColor");
        wire(roughness, outputId, "Roughness");
        wire(crack, outputId, "Emission");
        return;
    }

    const int opacity = add(NodeType::Float, "Opacity 濃さ", {1, 0, 0, 0});
    const int displace = add(NodeType::Float, "Displace 盛り上がり", {fire ? .35f : .7f, 0, 0, 0});
    const int age = add(NodeType::Float, "Age 経過秒", {0, 0, 0, 0});
    const int normal = add(NodeType::Normal, "表面の法線");
    const int world = add(NodeType::WorldPosition, "ワールド位置");
    const int camera = add(NodeType::CameraPosition, "カメラ位置");

    // もこもこの形：ノイズで球の表面を押し出す（頂点）。同じノイズを色にも使う（ピクセル）。
    const int billow = code("もこもこノイズ",
                            {{"P", "ローカル位置", V::Vector3, S::Object}, {"Seed", "模様のずれ", V::Float},
                             {"Age", "経過秒", V::Float}},
                            V::Float, "return ExplosionBillow(P, Seed, Age);");
    const int push = code("表面を押し出す",
                          {{"P", "ローカル位置", V::Vector3, S::Object}, {"Billow", "もこもこ", V::Float},
                           {"Seed", "模様のずれ", V::Float}, {"Age", "経過秒", V::Float},
                           {"Displace", "盛り上がり", V::Float}},
                          V::Vector3,
                          "float detail = ExplosionNoise3(P * 6.0 + Seed * 3.1 + Age * 0.8);\n"
                          "return normalize(P) * (Billow * 0.85 + detail * 0.15 - 0.35) * Displace;",
                          S::Object);
    const int vertex = add(NodeType::VertexOutput, "頂点を盛り上げる");
    const int rim = code("縁の明るさ",
                         {{"N", "法線", V::Vector3, S::World}, {"WorldPosition", "ワールド位置", V::Vector3, S::World},
                          {"Camera", "カメラ位置", V::Vector3, S::World}},
                         V::Float, "return ExplosionRim(N, WorldPosition, Camera);");
    const int alpha = code(fire ? "縁を柔らかく消す（炎）" : "縁を柔らかく消す（煙）",
                           {{"Opacity", "濃さ", V::Float}, {"Rim", "縁の明るさ", V::Float}, {"Billow", "もこもこ", V::Float},
                            {"WorldPosition", "ワールド位置", V::Vector3, S::World},
                            {"Camera", "カメラ位置", V::Vector3, S::World}},
                           V::Float,
                           fire ? "return saturate(Opacity * smoothstep(0.0, 0.45, Rim) * saturate(0.35 + Billow) *\n"
                                  "                ExplosionNearFade(WorldPosition, Camera));"
                                : "return saturate(Opacity * smoothstep(0.02, 0.4, Rim) * saturate(0.45 + Billow) *\n"
                                  "                ExplosionNearFade(WorldPosition, Camera));");
    wire(position, billow, "P");
    wire(seed, billow, "Seed");
    wire(age, billow, "Age");
    wire(position, push, "P");
    wire(billow, push, "Billow");
    wire(seed, push, "Seed");
    wire(age, push, "Age");
    wire(displace, push, "Displace");
    wire(push, vertex, "Offset");
    wire(normal, rim, "N");
    wire(world, rim, "WorldPosition");
    wire(camera, rim, "Camera");
    wire(opacity, alpha, "Opacity");
    wire(rim, alpha, "Rim");
    wire(billow, alpha, "Billow");
    wire(world, alpha, "WorldPosition");
    wire(camera, alpha, "Camera");
    wire(alpha, outputId, "Alpha");

    if (fire) {
        // 火球：正面ほど熱く、こぶの谷は冷える。温度を炎の色へ変え、熱いほど強く光らせる。
        const int temperature = code("炎の温度",
                                     {{"Heat", "熱さ", V::Float}, {"Rim", "縁の明るさ", V::Float},
                                      {"Billow", "もこもこ", V::Float}, {"P", "ローカル位置", V::Vector3, S::Object},
                                      {"Seed", "模様のずれ", V::Float}, {"Age", "経過秒", V::Float}},
                                     V::Float,
                                     "float flicker = ExplosionNoise3(P * 9.0 + Age * 6.0 + Seed);\n"
                                     "return Heat * (0.3 + 0.6 * Rim) * (0.6 + 0.5 * Billow) + flicker * 0.08 * Heat;");
        const int color = code("炎の色と光",
                               {{"Temperature", "温度", V::Float}, {"Heat", "熱さ", V::Float}, {"Rim", "縁の明るさ", V::Float},
                                {"Tint", "色", V::Vector4}},
                               V::Vector4,
                               "float glow = (1.0 + 2.5 * Heat * Heat) * (0.5 + 0.5 * Rim);\n"
                               "return float4(ExplosionFireColor(Temperature) * Tint.rgb * glow, 1.0);");
        wire(heat, temperature, "Heat");
        wire(rim, temperature, "Rim");
        wire(billow, temperature, "Billow");
        wire(position, temperature, "P");
        wire(seed, temperature, "Seed");
        wire(age, temperature, "Age");
        wire(temperature, color, "Temperature");
        wire(heat, color, "Heat");
        wire(rim, color, "Rim");
        wire(tint, color, "Tint");
        wire(color, outputId, "Color");
        return;
    }

    // 煙：上からの光で明るく下は暗い雲の色に、熱いうちは内側から燃える光を足す。
    const int cloud = code("雲の明るさ",
                           {{"N", "法線", V::Vector3, S::World}, {"Tint", "色", V::Vector4}, {"Billow", "もこもこ", V::Float}},
                           V::Vector4,
                           "float sky = saturate(normalize(N).y * 0.5 + 0.5);\n"
                           "return float4(Tint.rgb * lerp(0.22, 1.0, sky) * (0.55 + 0.5 * Billow), 1.0);");
    const int inner = code("内側で燃える光",
                           {{"N", "法線", V::Vector3, S::World}, {"Heat", "熱さ", V::Float}, {"Billow", "もこもこ", V::Float}},
                           V::Vector4,
                           "float sky = saturate(normalize(N).y * 0.5 + 0.5);\n"
                           "float inner = Heat * saturate(1.15 - Billow) * saturate(1.2 - sky);\n"
                           "return float4(ExplosionFireColor(0.2 + 0.5 * Heat) * inner * (0.4 + 2.0 * Heat), 0.0);");
    const int sum = add(NodeType::Add, "光を足す");
    wire(normal, cloud, "N");
    wire(tint, cloud, "Tint");
    wire(billow, cloud, "Billow");
    wire(normal, inner, "N");
    wire(heat, inner, "Heat");
    wire(billow, inner, "Billow");
    wire(cloud, sum, "A");
    wire(inner, sum, "B");
    wire(sum, outputId, "Color");
}
