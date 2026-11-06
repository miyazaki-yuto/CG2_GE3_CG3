#include "MaterialAsset.h"
#include <cmath>
#include <limits>
#include <stdexcept>
namespace {
using J = VisualScriptJson::JsonValue;
using namespace VisualScriptJson;
const char* Names[]{"Float", "Float2", "Float3", "Float4", "Int", "Bool"};
bool StringField(const J& j, const char* name, std::string& out, size_t limit,
                 bool optional = false) {
    const auto* v = j.Find(name);
    if (!v)
        return optional;
    if (v->type != J::Type::String || v->string.size() > limit)
        return false;
    out = v->string;
    return true;
}
} // namespace
void MaterialValues::Overlay(const MaterialValues& other) {
    for (const auto& [k, v] : other.parameters)
        parameters[k] = v;
    for (const auto& [k, v] : other.textures)
        textures[k] = v;
}
J MaterialValues::ToJson() const {
    auto j = Object(), params = Object(), images = Object();
    for (const auto& [id, p] : parameters) {
        if (static_cast<int>(p.value.type) < 0 || static_cast<int>(p.value.type) >= 6)
            throw std::runtime_error("材質の型が不正です。");
        auto v = Object();
        v.object["name"] = String(p.name);
        v.object["type"] = String(Names[static_cast<int>(p.value.type)]);
        auto a = Array();
        for (float f : p.value.floats)
            a.array.push_back(Number(f));
        v.object["values"] = a;
        v.object["integer"] = Number(p.value.integer);
        params.object[id] = v;
    }
    for (const auto& [id, t] : textures) {
        auto v = Object();
        v.object["guid"] = String(t.guid);
        v.object["srgb"] = Boolean(t.srgb);
        images.object[id] = v;
    }
    j.object["parameters"] = params;
    j.object["textures"] = images;
    return j;
}
bool MaterialValues::Read(const J& j, MaterialValues& out, std::string& error) {
    const auto fail = [&]() {
        error = "材質の上書きデータが不正です。";
        return false;
    };
    if (j.type != J::Type::Object)
        return fail();
    if ((j.Find("parameters") && j.Find("parameters")->type == J::Type::Array) ||
        (j.Find("textures") && j.Find("textures")->type == J::Type::Array)) {
        auto canonical = j;
        for (const auto* kind : {"parameters", "textures"})
            if (const auto* entries = j.Find(kind); entries && entries->type == J::Type::Array) {
                auto values = Object();
                for (auto item : entries->array) {
                    std::string id;
                    if (!StringField(item, "id", id, 160) || id.empty() ||
                        values.object.contains(id))
                        return fail();
                    item.object.erase("id");
                    if (std::string(kind) == "parameters" && !item.Find("values")) {
                        const auto* value = item.Find("value");
                        std::string type;
                        if (!value || !StringField(item, "type", type, 16))
                            return fail();
                        auto components = Array();
                        for (int k = 0; k < 4; ++k)
                            components.array.push_back(Number(0));
                        double integer = 0;
                        if (type == "Bool") {
                            if (value->type != J::Type::Boolean)
                                return fail();
                            integer = value->boolean ? 1 : 0;
                        } else if (type == "Int") {
                            if (value->type != J::Type::Number)
                                return fail();
                            integer = value->number;
                        } else if (type == "Float") {
                            if (value->type != J::Type::Number)
                                return fail();
                            components.array[0] = *value;
                        } else {
                            if (type == "Color")
                                item.object["type"] = String("Float4");
                            const size_t count = type == "Float2" ? 2 : type == "Float3" ? 3 : 4;
                            if (value->type != J::Type::Array || value->array.size() != count)
                                return fail();
                            for (size_t k = 0; k < count; ++k)
                                components.array[k] = value->array[k];
                        }
                        item.object["values"] = components;
                        item.object["integer"] = Number(integer);
                        item.object.erase("value");
                    }
                    values.object[id] = std::move(item);
                }
                canonical.object[kind] = std::move(values);
            }
        return Read(canonical, out, error);
    }
    MaterialValues next;
    if (const auto* p = j.Find("parameters")) {
        if (p->type != J::Type::Object || p->object.size() > 256)
            return fail();
        for (const auto& [id, v] : p->object) {
            if (id.empty() || id.size() > 160 || v.type != J::Type::Object)
                return fail();
            MaterialParameterOverride entry;
            std::string type;
            if (!StringField(v, "type", type, 16) || !StringField(v, "name", entry.name, 255, true))
                return fail();
            int t = 0;
            for (; t < 6 && type != Names[t]; ++t) {
            }
            if (t == 6)
                return fail();
            entry.value.type = static_cast<ShaderParameterType>(t);
            const auto* a = v.Find("values");
            const auto* integer = v.Find("integer");
            if (!a || a->type != J::Type::Array || a->array.size() != 4 || !integer ||
                integer->type != J::Type::Number ||
                integer->number < (std::numeric_limits<int32_t>::min)() ||
                integer->number > (std::numeric_limits<int32_t>::max)() ||
                std::floor(integer->number) != integer->number)
                return fail();
            for (int k = 0; k < 4; ++k) {
                if (a->array[k].type != J::Type::Number)
                    return fail();
                entry.value.floats[k] = static_cast<float>(a->array[k].number);
                if (!std::isfinite(entry.value.floats[k]))
                    return fail();
            }
            entry.value.integer = static_cast<int32_t>(integer->number);
            if (t == 5 && entry.value.integer != 0 && entry.value.integer != 1)
                return fail();
            next.parameters[id] = entry;
        }
    }
    if (const auto* images = j.Find("textures")) {
        if (images->type != J::Type::Object || images->object.size() > 128)
            return fail();
        for (const auto& [id, v] : images->object) {
            MaterialTextureValue t;
            const auto* s = v.Find("srgb");
            if (id.empty() || id.size() > 160 || !StringField(v, "guid", t.guid, 128) || !s ||
                s->type != J::Type::Boolean)
                return fail();
            t.srgb = s->boolean;
            next.textures[id] = t;
        }
    }
    out = std::move(next);
    error.clear();
    return true;
}
std::string MaterialAsset::Serialize() const {
    auto j = values.ToJson();
    j.object["format"] = String("CG2Material");
    j.object["version"] = Number(1);
    j.object["shaderGraphGuid"] = String(shaderGraphGuid);
    j.object["shaderName"] = String(shaderName);
    return Dump(j, true) + "\n";
}
bool MaterialAsset::Read(const std::string& text, MaterialAsset& out, std::string& error) {
    J j;
    MaterialAsset n;
    if (!JsonParser(text).Parse(j, error))
        return false;
    const auto *f = j.Find("format"), *v = j.Find("version");
    if (!f || f->type != J::Type::String || f->string != "CG2Material" || !v ||
        v->type != J::Type::Number || v->number != 1 ||
        !StringField(j, "shaderGraphGuid", n.shaderGraphGuid, 128, true) ||
        !StringField(j, "shaderName", n.shaderName, 128, true) ||
        (n.shaderGraphGuid.empty() == n.shaderName.empty())) {
        error = "材質の形式・シェーダー参照が不正です。";
        return false;
    }
    if (!MaterialValues::Read(j, n.values, error))
        return false;
    out = std::move(n);
    return true;
}
