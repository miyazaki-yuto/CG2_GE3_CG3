#include "VisualScriptPostNodes.h"
#include "AssetManager.h"
#include "Source/Rendering/PostEffectService.h"
#include <algorithm>
#include <cmath>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
using N = VisualScriptNodeType;
using T = VisualScriptValueType;
using P = VisualScriptPinDefinition;
using A = VisualScriptAuthoring;
using J = VisualScriptJson::JsonValue;
namespace PostNodes {
bool IsNode(N type) {
    return (type >= N::PlayPostEffect && type <= N::IsPostEffectPlaying) || type == N::HoldPostEffect;
}
bool IsGet(N type) {
    return type == N::GetPostEffectFloat || type == N::IsPostEffectPlaying;
}
bool IsLatent(N type) {
    return type == N::PlayPostEffect || type == N::TweenPostEffectFloat;
}
const char* Name(N type) {
    switch (type) {
    case N::HoldPostEffect:
        return "HoldPostEffect";
    case N::PlayPostEffect:
        return "PlayPostEffect";
    case N::StopPostEffect:
        return "StopPostEffect";
    case N::SetPostEffectFloat:
        return "SetPostEffectFloat";
    case N::TweenPostEffectFloat:
        return "TweenPostEffectFloat";
    case N::GetPostEffectFloat:
        return "GetPostEffectFloat";
    case N::IsPostEffectPlaying:
        return "IsPostEffectPlaying";
    default:
        return "Unknown";
    }
}
const std::vector<P>& Inputs(N type) {
    static const std::vector<P> get{{"カメラ（未接続なら全体）", T::GameObject}},
        action{{"実行", T::Execution}, {"カメラ（未接続なら全体）", T::GameObject}},
        set{{"実行", T::Execution}, {"カメラ", T::GameObject}, {"値", T::Float}},
        tween{{"実行", T::Execution},
              {"カメラ", T::GameObject},
              {"開始値", T::Float},
              {"終了値", T::Float},
              {"時間", T::Float}},
        play{{"実行", T::Execution}, {"カメラ", T::GameObject},  {"強さ", T::Float},
             {"維持時間", T::Float}, {"フェードイン", T::Float}, {"フェードアウト", T::Float}};
    return IsGet(type)                       ? get
           : type == N::SetPostEffectFloat   ? set
           : type == N::TweenPostEffectFloat ? tween
           : (type == N::PlayPostEffect || type == N::HoldPostEffect)       ? play
                                             : action;
}
const std::vector<P>& Outputs(N type) {
    static const std::vector<P> action{{"次", T::Execution}},
        latent{{"次", T::Execution}, {"完了", T::Execution}}, number{{"値", T::Float}},
        boolean{{"再生中", T::Boolean}};
    return IsLatent(type)                   ? latent
           : type == N::GetPostEffectFloat  ? number
           : type == N::IsPostEffectPlaying ? boolean
                                            : action;
}
std::string PinName(N type, bool output, int index) {
    if (output)
        return IsGet(type) ? "Value" : index == 1 ? "Completed" : "Next";
    if (IsGet(type))
        return "Camera";
    if (index == 0)
        return "Execution";
    if (index == 1)
        return "Camera";
    if ((type == N::PlayPostEffect || type == N::HoldPostEffect)) {
        const char* names[]{"Strength", "Hold", "FadeIn", "FadeOut"};
        return names[index - 2];
    }
    if (type == N::TweenPostEffectFloat) {
        const char* names[]{"From", "To", "Duration"};
        return names[index - 2];
    }
    return "Value";
}
std::vector<A::Parameter> Parameters(N type) {
    using F = A::Field;
    const auto p = [](const char* key, const char* label, const char* kind,
                      double low = -3.402823466e38, double high = 3.402823466e38) {
        return A::Parameter{key, label, label, kind, F::PostSetting, low, high};
    };
    std::vector<A::Parameter> result{p("Asset", "画面効果アセット", "string"),
                                     p("Channel", "演出チャンネル", "string")};
    if ((type == N::PlayPostEffect || type == N::HoldPostEffect)) {
        for (auto item :
             {p("Strength", "強さ", "float", 0, 1), p("FadeIn", "フェードイン", "float", 0, 86400),
              p("Hold", "維持時間", "float", 0, 86400),
              p("FadeOut", "フェードアウト", "float", 0, 86400),
              p("Scope", "適用範囲", "integer", -1, 2), p("Repeat", "連続発生時", "integer", 0, 2),
              p("Easing", "補間", "integer", 0, 3), p("Curve", "強さカーブ", "array")})
            result.push_back(item);
    }
    if (type == N::SetPostEffectFloat || type == N::GetPostEffectFloat ||
        type == N::TweenPostEffectFloat)
        result.push_back(p("Parameter", "項目", "string"));
    if (type == N::SetPostEffectFloat)
        result.push_back({"Value", "値", "値", "float", F::Float});
    if (type == N::TweenPostEffectFloat) {
        result.push_back({"From", "開始値", "開始値", "float", F::Float});
        result.push_back({"To", "終了値", "終了値", "float", F::FloatB});
        result.push_back(p("Duration", "時間", "float", 0, 86400));
        result.push_back(p("Easing", "補間", "integer", 0, 3));
    }
    return result;
}
J Get(const VisualScriptNode& n, const std::string& key) {
    using namespace VisualScriptJson;
    const auto& o = n.effectOptions;
    if (key == "Asset")
        return String(n.effectAsset);
    if (key == "Parameter")
        return String(n.effectParameter);
    if (key == "Channel")
        return String(o.channel);
    if (key == "Strength")
        return Number(o.strength);
    if (key == "FadeIn")
        return Number(o.attack);
    if (key == "Hold" || key == "Duration")
        return Number(o.hold);
    if (key == "FadeOut")
        return Number(o.release);
    if (key == "Scope")
        return Number(o.scope);
    if (key == "Repeat")
        return Number(static_cast<int>(o.repeat));
    if (key == "Easing")
        return Number(o.easing);
    auto list = Array();
    for (const auto& p : o.curve) {
        auto point = Array();
        point.array = {Number(p.time), Number(p.value)};
        list.array.push_back(point);
    }
    return list;
}
static bool Assign(VisualScriptNode& node, const std::string& key, const J& value,
                   std::string& error, bool validate) {
    auto n = node;
    auto& o = n.effectOptions;
    const auto bad = [&]() {
        error = "画面効果の設定が不正です: " + key;
        return false;
    };
    if (key == "Asset" || key == "Parameter" || key == "Channel") {
        if (value.type != J::Type::String || value.string.size() > (key == "Parameter" ? 512 : 128))
            return bad();
        (key == "Asset"       ? n.effectAsset
         : key == "Parameter" ? n.effectParameter
                              : o.channel) = value.string;
    } else if (key == "Curve") {
        if (value.type != J::Type::Array || value.array.size() > 64)
            return bad();
        o.curve.clear();
        for (const auto& point : value.array) {
            if (point.type != J::Type::Array || point.array.size() != 2 ||
                point.array[0].type != J::Type::Number || point.array[1].type != J::Type::Number)
                return bad();
            o.curve.push_back({static_cast<float>(point.array[0].number),
                               static_cast<float>(point.array[1].number)});
        }
    } else {
        if (value.type != J::Type::Number || !std::isfinite(value.number))
            return bad();
        const float v = static_cast<float>(value.number);
        if (key == "Strength")
            o.strength = v;
        else if (key == "FadeIn")
            o.attack = v;
        else if (key == "Hold" || key == "Duration")
            o.hold = v;
        else if (key == "FadeOut")
            o.release = v;
        else {
            if (std::floor(value.number) != value.number)
                return bad();
            if (key == "Scope") {
                if (value.number < -1 || value.number > 2)
                    return bad();
                o.scope = static_cast<int>(value.number);
            } else if (key == "Repeat") {
                if (value.number < 0 || value.number > 2)
                    return bad();
                o.repeat = static_cast<Rendering::PostRepeat>(static_cast<int>(value.number));
            } else if (key == "Easing") {
                if (value.number < 0 || value.number > 3)
                    return bad();
                o.easing = static_cast<int>(value.number);
            } else
                return bad();
        }
    }
    if (validate && !o.Validate(error))
        return false;
    node = std::move(n);
    error.clear();
    return true;
}
J Write(const VisualScriptNode& node) {
    auto result = VisualScriptJson::Object();
    for (const auto& p : Parameters(node.type))
        if (p.field == A::Field::PostSetting)
            result.object[p.id] = Get(node, p.id);
    return result;
}
bool Set(VisualScriptNode& node, const std::string& key, const J& value, std::string& error) {
    return Assign(node, key, value, error, true);
}
bool Read(VisualScriptNode& node, const J& json, std::string& error) {
    if (json.type != J::Type::Object) {
        error = "postEffect must be an object.";
        return false;
    }
    auto next = node;
    const auto specs = Parameters(node.type);
    for (const auto& [key, value] : json.object) {
        if (std::none_of(specs.begin(), specs.end(), [&](const auto& p) {
                return p.id == key && p.field == A::Field::PostSetting;
            })) {
            error = "Unknown screen effect field: " + key;
            return false;
        }
        if (!Assign(next, key, value, error, false))
            return false;
    }
    if (!next.effectOptions.Validate(error))
        return false;
    node = std::move(next);
    return true;
}
bool Draw(VisualScriptNode& node, AssetManager* assets, float width,
          const std::function<void(float)>& row, int mode) {
#ifdef USE_IMGUI
    bool edit = false;
    float y = 0;
    const auto line = [&]() {
        row(y);
        y += 28;
        ImGui::SetNextItemWidth(width);
    };
    const auto change = [&](bool changed) { edit |= changed || ImGui::IsItemActivated(); };
    const auto text = [&](const char* label, std::string& value) {
        std::array<char, 1025> buffer{};
        std::copy_n(value.data(), (std::min)(value.size(), buffer.size() - 1), buffer.data());
        line();
        if (ImGui::InputText(label, buffer.data(), buffer.size()))
            value = buffer.data();
        change(false);
    };
    line();
    const auto file = assets ? assets->GetAssetPath(node.effectAsset) : std::string{};
    if (ImGui::BeginCombo("画面効果", file.empty() ? "アセットを選択" : file.c_str())) {
        if (node.type == N::StopPostEffect &&
            ImGui::Selectable("すべて", node.effectAsset.empty())) {
            node.effectAsset.clear();
            edit = true;
        }
        if (assets)
            for (const auto& [guid, path] : assets->Effects().Candidates())
                if (ImGui::Selectable(path.c_str(), guid == node.effectAsset)) {
                    node.effectAsset = guid;
                    edit = true;
                }
        ImGui::EndCombo();
    }
    if (ImGui::BeginDragDropTarget()) {
        if (const auto* p = ImGui::AcceptDragDropPayload("CG2_ASSET_GUID")) {
            if (p->DataSize > 1 && p->DataSize <= 129) {
                const std::string guid(static_cast<const char*>(p->Data),
                                       strnlen_s(static_cast<const char*>(p->Data), p->DataSize));
                const auto* asset = assets ? assets->FindAsset(guid) : nullptr;
                if (asset && (asset->type == AssetType::ShaderGraph ||
                              asset->type == AssetType::PostStack)) {
                    node.effectAsset = guid;
                    edit = true;
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    if (mode == 2) {
        text("アセットGUID", node.effectAsset);
        text("チャンネル", node.effectOptions.channel);
    } else if (!node.effectOptions.channel.empty() || node.effectOptions.scope != -1 ||
               node.effectOptions.repeat != Rendering::PostRepeat::Restart ||
               !node.effectOptions.curve.empty()) {
        line();
        ImGui::TextDisabled("詳細設定あり（詳細モードで確認）");
    }
    if (node.type == N::GetPostEffectFloat || node.type == N::SetPostEffectFloat ||
        node.type == N::TweenPostEffectFloat) {
        std::string issue;
        auto asset = assets && !node.effectAsset.empty()
                         ? assets->Effects().Load(node.effectAsset, issue)
                         : nullptr;
        line();
        if (ImGui::BeginCombo("項目", node.effectParameter.c_str())) {
            if (asset)
                for (const auto& p : assets->Effects().Parameters(*asset))
                    if (ImGui::Selectable(p.label.c_str(), p.key == node.effectParameter)) {
                        node.effectParameter = p.key;
                        edit = true;
                    }
            ImGui::EndCombo();
        }
        if (mode == 2)
            text("項目ID／名前", node.effectParameter);
    }
    const auto number = [&](const char* label, float& value, float low, float high) {
        line();
        change(ImGui::DragFloat(label, &value, .001f, low, high, "%.6g",
                                ImGuiSliderFlags_AlwaysClamp));
    };
    if (node.type == N::SetPostEffectFloat)
        number("値", node.floatValue, -1e6f, 1e6f);
    if (node.type == N::TweenPostEffectFloat) {
        number("開始値", node.floatValue, -1e6f, 1e6f);
        number("終了値", node.floatValueB, -1e6f, 1e6f);
        number("時間", node.effectOptions.hold, 0, 86400);
    }
    if ((node.type == N::PlayPostEffect || node.type == N::HoldPostEffect)) {
        number("強さ", node.effectOptions.strength, 0, 1);
        if(node.type != N::HoldPostEffect)number("維持時間", node.effectOptions.hold, 0, 86400);
        number("フェードイン", node.effectOptions.attack, 0, 86400);
        number("フェードアウト", node.effectOptions.release, 0, 86400);
        if (mode == 2) {
            int scope = node.effectOptions.scope + 1;
            line();
            if (ImGui::Combo("適用範囲", &scope,
                             "アセットの設定\0ゲーム映像（HDR）\0UIの前\0ゲームUIを含む\0")) {
                node.effectOptions.scope = scope - 1;
                edit = true;
            }
            int repeat = static_cast<int>(node.effectOptions.repeat);
            line();
            if (ImGui::Combo("連続発生時", &repeat, "再開始\0残り時間を延長\0強い演出を優先\0")) {
                node.effectOptions.repeat = static_cast<Rendering::PostRepeat>(repeat);
                edit = true;
            }
            line();
            bool custom = !node.effectOptions.curve.empty();
            if (node.type != N::HoldPostEffect && ImGui::Checkbox("カーブで強さを指定", &custom)) {
                node.effectOptions.curve =
                    custom ? std::vector<Rendering::PostCurveKey>{{0, 1}, {1, 0}}
                           : std::vector<Rendering::PostCurveKey>{};
                edit = true;
            }
            if (custom && node.type != N::HoldPostEffect) {
                for (size_t i = 0; i < node.effectOptions.curve.size() && i < 16; ++i) {
                    auto& point = node.effectOptions.curve[i];
                    ImGui::PushID(static_cast<int>(i));
                    line();
                    float values[]{point.time, point.value};
                    if (ImGui::DragFloat2("時刻 / 強さ", values, .005f, 0, 1, "%.3f",
                                          ImGuiSliderFlags_AlwaysClamp)) {
                        point.value = values[1];
                        if (i > 0 && i + 1 < node.effectOptions.curve.size()) {
                            const float low = std::nextafter(node.effectOptions.curve[i - 1].time,
                                                             1.f),
                                        high = std::nextafter(node.effectOptions.curve[i + 1].time,
                                                              0.f);
                            if (low <= high)
                                point.time = std::clamp(values[0], low, high);
                        }
                        edit = true;
                    }
                    change(false);
                    ImGui::PopID();
                }
                line();
                if (node.effectOptions.curve.size() < 16 && ImGui::Button("カーブの点を追加")) {
                    size_t best = 1;
                    for (size_t i = 2; i < node.effectOptions.curve.size(); ++i)
                        if (node.effectOptions.curve[i].time -
                                node.effectOptions.curve[i - 1].time >
                            node.effectOptions.curve[best].time -
                                node.effectOptions.curve[best - 1].time)
                            best = i;
                    const auto a = node.effectOptions.curve[best - 1],
                               b = node.effectOptions.curve[best];
                    node.effectOptions.curve.insert(
                        node.effectOptions.curve.begin() + best,
                        {(a.time + b.time) * .5f, (a.value + b.value) * .5f});
                    edit = true;
                }
                line();
                if (node.effectOptions.curve.size() > 2 && ImGui::Button("最後の中間点を削除")) {
                    node.effectOptions.curve.erase(node.effectOptions.curve.end() - 2);
                    edit = true;
                }
            }
        }
    } // detailed playback settings
    if (IsLatent(node.type)) {
        line();
        change(ImGui::Combo("補間", &node.effectOptions.easing, "線形\0なめらか\0加速\0減速\0"));
    }
    return edit;
#else
    (void)mode;
    (void)node;
    (void)assets;
    (void)width;
    (void)row;
    return false;
#endif
}
} // namespace PostNodes
