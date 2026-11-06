#include "Material.h"
#include <algorithm>
#include <cmath>
using J = VisualScriptJson::JsonValue;
bool Material::SetParameter(const std::string& key, const ShaderParameterValue& value,
                            std::string& error, Layer layer) {
    SynchronizeDefinition();
    auto name = parameterNamesById_.find(key);
    const auto parameterName = name == parameterNamesById_.end() ? key : name->second;
    auto p = parameters_.find(parameterName);
    if (p == parameters_.end() || p->second.type != value.type) {
        error = "材質の項目が見つからないか型が違います: " + key;
        return false;
    }
    if (!std::all_of(value.floats.begin(), value.floats.end(),
                     [](float v) { return std::isfinite(v); }) ||
        (value.type == ShaderParameterType::Bool && value.integer != 0 && value.integer != 1)) {
        error = "材質の値が不正です。";
        return false;
    }
    const auto id = parameterIdsByName_.at(parameterName);
    (layer == Layer::Runtime ? runtime_ : authored_).parameters[id] = {parameterName, value};
    parameters_[parameterName] = layer == Layer::Authored && runtime_.parameters.contains(id)
                                     ? runtime_.parameters.at(id).value
                                     : value;
    error.clear();
    return true;
}
std::string Material::ParameterId(const std::string& name) const {
    const_cast<Material*>(this)->SynchronizeDefinition();
    if (parameterNamesById_.contains(name))
        return name;
    auto p = parameterIdsByName_.find(name);
    return p == parameterIdsByName_.end() ? std::string{} : p->second;
}

const ShaderParameterValue* Material::FindParameter(const std::string& id) const {
    const_cast<Material*>(this)->SynchronizeDefinition();
    auto i = parameterNamesById_.find(id);
    return GetParameter(i == parameterNamesById_.end() ? id : i->second);
}
bool Material::SetImage(const std::string& key, const std::string& guid, bool srgb,
                        std::string& error, Layer layer) {
    SynchronizeDefinition();
    for (const auto& p : TextureDefinitions())
        if (p.id == key || p.name == key) {
            if (guid.size() > 128) {
                error = "画像GUIDが不正です。";
                return false;
            }
            (layer == Layer::Runtime ? runtime_ : authored_).textures[p.id] = {guid, srgb};
            if (layer == Layer::Authored && runtime_.textures.contains(p.id)) {
                const auto& t = runtime_.textures.at(p.id);
                textures_[p.id] = {t.guid, t.srgb};
            } else
                textures_[p.id] = {guid, srgb};
            error.clear();
            return true;
        }
    error = "材質の画像項目がありません: " + key;
    return false;
}
bool Material::ResetParameter(const std::string& key, Layer layer) {
    const auto id = ParameterId(key);
    auto& values = layer == Layer::Runtime ? runtime_ : authored_;
    const bool changed = values.parameters.erase(id.empty() ? key : id) != 0;
    valuesDirty_ |= changed;
    if (changed)
        SynchronizeDefinition();
    return changed;
}
bool Material::ResetImage(const std::string& key, Layer layer) {
    auto id = key;
    for (const auto& p : TextureDefinitions())
        if (p.name == key)
            id = p.id;
    auto& v = layer == Layer::Runtime ? runtime_ : authored_;
    const bool changed = v.textures.erase(id) != 0;
    valuesDirty_ |= changed;
    if (changed)
        SynchronizeDefinition();
    return changed;
}
void Material::ResetRuntime() {
    runtime_ = {};
    valuesDirty_ = true;
    SynchronizeDefinition();
}
void Material::BindAsset(std::shared_ptr<MaterialAssetSource> source) {
    asset_ = std::move(source);
    assetGeneration_ = 0;
    valuesDirty_ = true;
    SynchronizeDefinition();
}
const std::string& Material::AssetGuid() const {
    static const std::string empty;
    return asset_ ? asset_->guid : empty;
}
MaterialValues Material::AuthoredValues() const {
    auto result = inherited_;
    result.Overlay(authored_);
    return result;
}
MaterialValues Material::CaptureEffective() const {
    const_cast<Material*>(this)->SynchronizeDefinition();
    MaterialValues v;
    for (const auto& p : GetParameterDefinitions())
        if (const auto* value = GetParameter(p.name))
            v.parameters[p.id.empty() ? p.name : p.id] = {p.name, *value};
    for (const auto& t : TextureDefinitions()) {
        auto i = textures_.find(t.id);
        v.textures[t.id] = i == textures_.end()
                               ? MaterialTextureValue{t.guid, t.srgb}
                               : MaterialTextureValue{i->second.guid, i->second.srgb};
    }
    return v;
}
void Material::SetInheritance(const MaterialValues& inherited, const MaterialValues& local) {
    inherited_ = inherited;
    authored_ = local;
    valuesDirty_ = true;
    SynchronizeDefinition();
}
J Material::BindingJson() const {
    using namespace VisualScriptJson;
    auto j = Object();
    j.object["assetGuid"] = String(AssetGuid());
    j.object["inherited"] = inherited_.ToJson();
    j.object["overrides"] = authored_.ToJson();
    return j;
}
bool Material::RestoreBinding(const J& j, std::string& error) {
    MaterialValues inherited, local;
    if (j.type != J::Type::Object) {
        error = "材質参照が不正です。";
        return false;
    }
    if (const auto* v = j.Find("inherited"))
        if (!MaterialValues::Read(*v, inherited, error))
            return false;
    if (const auto* v = j.Find("overrides"))
        if (!MaterialValues::Read(*v, local, error))
            return false;
    if (const auto* v = j.Find("values"))
        if (!MaterialValues::Read(*v, local, error))
            return false;
    SetInheritance(inherited, local);
    return true;
}
const std::vector<std::string>& Material::Unapplied() const {
    const_cast<Material*>(this)->SynchronizeDefinition();
    return unapplied_;
}
std::shared_ptr<Material> Material::RuntimeCopy() const {
    auto copy = std::make_shared<Material>(*this);
    copy->runtime_ = {};
    copy->valuesDirty_ = true;
    return copy;
}
