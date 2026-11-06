#include "ShaderParameterPresentation.h"
#include <cmath>
namespace {
using J = VisualScriptJson::JsonValue;
J Number(double v) {
    J j;
    j.type = J::Type::Number;
    j.number = v;
    return j;
}
J Bool(bool v) {
    J j;
    j.type = J::Type::Boolean;
    j.boolean = v;
    return j;
}
J String(const std::string& v) {
    J j;
    j.type = J::Type::String;
    j.string = v;
    return j;
}
} // namespace
bool ShaderParameterUI::Validate(const ShaderParameterPresentation& p, std::string& error) {
    error.clear();
    if (p.displayName.size() > 255 || p.description.size() > 2048 || p.category.size() > 128 ||
        p.conditionId.size() > 160 || p.defaultTexture.size() > 128 || !std::isfinite(p.minimum) ||
        !std::isfinite(p.maximum) || p.minimum > p.maximum || !std::isfinite(p.step) ||
        p.step <= 0 || static_cast<int>(p.control) < 0 || static_cast<int>(p.control) > 3) {
        error = "公開設定の名前・範囲・刻みが不正です。";
        return false;
    }
    for (float v : p.defaultValue)
        if (!std::isfinite(v)) {
            error = "初期値は有限値で指定してください。";
            return false;
        }
    return true;
}
VisualScriptJson::JsonValue ShaderParameterUI::Serialize(const ShaderParameterPresentation& p) {
    J j;
    j.type = J::Type::Object;
    j.object["exposed"] = Bool(p.exposed);
    j.object["range"] = Bool(p.range);
    j.object["showWhen"] = Bool(p.showWhen);
    j.object["displayName"] = String(p.displayName);
    j.object["description"] = String(p.description);
    j.object["category"] = String(p.category);
    j.object["conditionId"] = String(p.conditionId);
    j.object["minimum"] = Number(p.minimum);
    j.object["maximum"] = Number(p.maximum);
    j.object["step"] = Number(p.step);
    j.object["control"] = Number(static_cast<int>(p.control));
    j.object["defaultsCaptured"] = Bool(p.defaultsCaptured);
    j.object["defaultTexture"] = String(p.defaultTexture);
    j.object["defaultSrgb"] = Bool(p.defaultSrgb);
    J values;
    values.type = J::Type::Array;
    for (float v : p.defaultValue)
        values.array.push_back(Number(v));
    j.object["defaultValue"] = values;
    return j;
}
bool ShaderParameterUI::Read(const J* json, ShaderParameterPresentation& p, std::string& error) {
    if (!json)
        return true;
    if (json->type != J::Type::Object) {
        error = "公開設定はオブジェクトで指定してください。";
        return false;
    }
    auto boolean = [&](const char* key, bool& value) {
        auto* j = json->Find(key);
        if (!j)
            return true;
        if (j->type != J::Type::Boolean)
            return false;
        value = j->boolean;
        return true;
    };
    auto number = [&](const char* key, float& value) {
        auto* j = json->Find(key);
        if (!j)
            return true;
        if (j->type != J::Type::Number)
            return false;
        value = static_cast<float>(j->number);
        return true;
    };
    auto string = [&](const char* key, std::string& value) {
        auto* j = json->Find(key);
        if (!j)
            return true;
        if (j->type != J::Type::String)
            return false;
        value = j->string;
        return true;
    };
    if (!boolean("exposed", p.exposed) || !boolean("range", p.range) ||
        !boolean("showWhen", p.showWhen) || !boolean("defaultsCaptured", p.defaultsCaptured) ||
        !boolean("defaultSrgb", p.defaultSrgb) || !number("minimum", p.minimum) ||
        !number("maximum", p.maximum) || !number("step", p.step) ||
        !string("displayName", p.displayName) || !string("description", p.description) ||
        !string("category", p.category) || !string("conditionId", p.conditionId) ||
        !string("defaultTexture", p.defaultTexture)) {
        error = "公開設定のフィールド型が不正です。";
        return false;
    }
    if (const auto* c = json->Find("control")) {
        if (c->type != J::Type::Number || c->number < 0 || c->number > 3 ||
            std::floor(c->number) != c->number) {
            error = "入力方式が不正です。";
            return false;
        }
        p.control = static_cast<ShaderParameterPresentation::Control>(static_cast<int>(c->number));
    }
    if (const auto* v = json->Find("defaultValue")) {
        if (v->type != J::Type::Array || v->array.size() != 4) {
            error = "初期値の形式が不正です。";
            return false;
        }
        for (int i = 0; i < 4; ++i) {
            if (v->array[i].type != J::Type::Number) {
                error = "初期値は数値で指定してください。";
                return false;
            }
            p.defaultValue[i] = static_cast<float>(v->array[i].number);
        }
    }
    return Validate(p, error);
}
