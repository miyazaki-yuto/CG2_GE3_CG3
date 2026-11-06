#include "PostEffectData.h"
#include <algorithm>
#include <cmath>
#include <set>
using namespace VisualScriptJson;
namespace Rendering {
float PostEase(float value, int easing) {
    const float t = std::clamp(value, 0.f, 1.f);
    return easing == 1   ? t * t * (3 - 2 * t)
           : easing == 2 ? t * t
           : easing == 3 ? 1 - (1 - t) * (1 - t)
                         : t;
}
bool PostPlayOptions::Validate(std::string& error) const {
    if (!std::isfinite(strength) || strength < 0 || strength > 1 || !std::isfinite(attack) ||
        !std::isfinite(hold) || !std::isfinite(release) || attack < 0 || hold < 0 || release < 0 ||
        !std::isfinite(Duration()) || Duration() > 86400 || scope < -1 || scope > 2 || easing < 0 ||
        easing > 3 || repeat < PostRepeat::Restart || repeat > PostRepeat::Stronger ||
        channel.size() > 128 || curve.size() > 64) {
        error = "画面効果の強さ・時間・補間設定が不正です。";
        return false;
    }
    float previous = -1;
    for (const auto& key : curve) {
        if (!std::isfinite(key.time) || !std::isfinite(key.value) || key.time < 0 || key.time > 1 ||
            key.value < 0 || key.value > 1 || key.time <= previous) {
            error = "カーブは時間0〜1を昇順に、強さ0〜1で指定してください。";
            return false;
        }
        previous = key.time;
    }
    if (!curve.empty() && (curve.size() < 2 || curve.front().time != 0 || curve.back().time != 1)) {
        error = "カーブには時刻0と1の点が必要です。";
        return false;
    }
    error.clear();
    return true;
}
float PostPlayOptions::Weight(float elapsed) const {
    if (Duration() <= 0 || elapsed >= Duration())
        return 0;
    if (!curve.empty()) {
        const float t = std::clamp(elapsed / Duration(), 0.f, 1.f);
        for (size_t i = 1; i < curve.size(); ++i)
            if (t <= curve[i].time) {
                const auto& a = curve[i - 1];
                const auto& b = curve[i];
                return strength *
                       (a.value +
                        (b.value - a.value) * PostEase((t - a.time) / (b.time - a.time), easing));
            }
        return 0;
    }
    if (attack > 0 && elapsed < attack)
        return strength * PostEase(elapsed / attack, easing);
    if (elapsed < attack + hold)
        return strength;
    return release > 0 ? strength * (1 - PostEase((elapsed - attack - hold) / release, easing)) : 0;
}
std::string PostStackAsset::Serialize() const {
    auto root = Object();
    root.object["format"] = String("CG2PostStack");
    root.object["version"] = Number(1);
    root.object["scope"] = Number(static_cast<int>(scope));
    auto list = Array();
    for (const auto& e : entries) {
        auto item = Object();
        item.object["id"] = String(e.id);
        item.object["graphGuid"] = String(e.graph);
        item.object["enabled"] = Boolean(e.enabled);
        item.object["strength"] = Number(e.strength);
        auto params = Object();
        for (const auto& [key, value] : e.parameters)
            params.object[key] = Number(value);
        item.object["parameters"] = params;
        list.array.push_back(item);
    }
    root.object["entries"] = list;
    return Dump(root, true) + "\n";
}
bool PostStackAsset::Read(const std::string& text, PostStackAsset& out, std::string& error) {
    JsonValue root;
    PostStackAsset next;
    if (!JsonParser(text).Parse(root, error))
        return false;
    const auto fail = [&]() {
        error = "画面効果セットの形式・項目が不正です。";
        return false;
    };
    const auto *format = root.Find("format"), *version = root.Find("version"),
               *scopeValue = root.Find("scope"), *entriesValue = root.Find("entries");
    if (!format || format->type != JsonValue::Type::String || format->string != "CG2PostStack" ||
        !version || version->type != JsonValue::Type::Number || version->number != 1 ||
        !scopeValue || scopeValue->type != JsonValue::Type::Number || scopeValue->number < 0 ||
        scopeValue->number > 2 || std::floor(scopeValue->number) != scopeValue->number ||
        !entriesValue || entriesValue->type != JsonValue::Type::Array ||
        entriesValue->array.size() > 32)
        return fail();
    next.scope = static_cast<PostScope>(static_cast<int>(scopeValue->number));
    std::set<std::string> ids;
    for (const auto& item : entriesValue->array) {
        const auto *id = item.Find("id"), *graph = item.Find("graphGuid"),
                   *enabled = item.Find("enabled"), *strengthValue = item.Find("strength"),
                   *parameters = item.Find("parameters");
        if (!id || id->type != JsonValue::Type::String || id->string.empty() ||
            id->string.size() > 128 || !ids.insert(id->string).second || !graph ||
            graph->type != JsonValue::Type::String || graph->string.empty() ||
            graph->string.size() > 128 || !enabled || enabled->type != JsonValue::Type::Boolean ||
            !strengthValue || strengthValue->type != JsonValue::Type::Number ||
            !std::isfinite(strengthValue->number) || strengthValue->number < 0 ||
            strengthValue->number > 1 || !parameters ||
            parameters->type != JsonValue::Type::Object || parameters->object.size() > 64)
            return fail();
        PostStackEntry entry;
        entry.id = id->string;
        entry.graph = graph->string;
        entry.enabled = enabled->boolean;
        entry.strength = static_cast<float>(strengthValue->number);
        for (const auto& [key, value] : parameters->object) {
            if (key.empty() || key.size() > 256 || value.type != JsonValue::Type::Number ||
                !std::isfinite(value.number) || std::abs(value.number) > 1e30)
                return fail();
            entry.parameters[key] = value.number;
        }
        next.entries.push_back(std::move(entry));
    }
    out = std::move(next);
    error.clear();
    return true;
}
} // namespace Rendering
