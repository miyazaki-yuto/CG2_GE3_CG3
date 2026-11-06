#include "ModelRendererComponent.h"
#include "Material.h"
#include <algorithm>
#include <cmath>
std::shared_ptr<Material> ModelRendererComponent::GetAuthoredShaderMaterial(uint32_t slot) const {
    return slot < shaderMaterials_.size() ? shaderMaterials_[slot] : nullptr;
}
std::shared_ptr<Material> ModelRendererComponent::EnsureRuntimeMaterial(uint32_t slot,
                                                                        std::string& error) {
    if (slot >= shaderMaterials_.size()) {
        error = "対象の材質スロットにShader Materialが必要です。";
        return {};
    }
    if (slot < runtimeMaterialSuppressed_.size() && runtimeMaterialSuppressed_[slot]) {
        error = "対象のスロットは実行中の処理で材質が解除されています。";
        return {};
    }
    if (slot < runtimeMaterials_.size() && runtimeMaterials_[slot])
        return runtimeMaterials_[slot];
    if (!shaderMaterials_[slot]) {
        error = "対象のスロットに材質がありません。";
        return {};
    }
    if (runtimeMaterials_.size() < shaderMaterials_.size())
        runtimeMaterials_.resize(shaderMaterials_.size());
    if (!runtimeMaterials_[slot]) {
        runtimeMaterials_[slot] = shaderMaterials_[slot]->RuntimeCopy();
        effectiveMaterialsDirty_ = true;
    }
    return runtimeMaterials_[slot];
}
void ModelRendererComponent::SetRuntimeMaterial(uint32_t slot, std::shared_ptr<Material> value) {
    if (slot >= shaderMaterials_.size())
        return;
    CancelMaterialTweens(slot);
    if (runtimeMaterials_.size() < shaderMaterials_.size())
        runtimeMaterials_.resize(shaderMaterials_.size());
    if(runtimeMaterialSuppressed_.size()<shaderMaterials_.size())runtimeMaterialSuppressed_.resize(shaderMaterials_.size());
    runtimeMaterialSuppressed_[slot]=false;
    runtimeMaterials_[slot] = std::move(value);
    effectiveMaterialsDirty_ = true;
}
bool ModelRendererComponent::ResetRuntimeMaterial(uint32_t slot) {
    if (slot >= shaderMaterials_.size())
        return false;
    CancelMaterialTweens(slot);
    if(slot<runtimeMaterialSuppressed_.size())runtimeMaterialSuppressed_[slot]=false;
    if (slot < runtimeMaterials_.size())
        runtimeMaterials_[slot].reset();
    effectiveMaterialsDirty_ = true;
    return true;
}
bool ModelRendererComponent::SetRuntimeParameter(uint32_t slot, const std::string& id,
                                                 const ShaderParameterValue& value,
                                                 std::string& error) {
    auto m = EnsureRuntimeMaterial(slot, error);
    if (!m)
        return false;
    const auto* p = m->FindParameter(id);
    if (!p || p->type != value.type) {
        error = "材質の項目がないか型が変わっています: " + id;
        return false;
    }
    if (!m->SetParameter(id, value, error, Material::Layer::Runtime))
        return false;
    CancelMaterialTweens(slot, m->ParameterId(id));
    return true;
}
bool ModelRendererComponent::SetRuntimeImage(uint32_t slot, const std::string& id,
                                             const std::string& guid, bool srgb,
                                             std::string& error) {
    auto m = EnsureRuntimeMaterial(slot, error);
    if (!m || !m->SetImage(id, guid, srgb, error, Material::Layer::Runtime))
        return false;
    CancelMaterialTweens(slot, id);
    return true;
}
bool ModelRendererComponent::ResetRuntimeParameter(uint32_t slot, const std::string& id,
                                                   std::string& error) {
    auto m = EnsureRuntimeMaterial(slot, error);
    if (!m)
        return false;
    const auto key = m->ParameterId(id);
    if (key.empty()) {
        for (const auto& t : m->TextureDefinitions())
            if (t.id == id || t.name == id) {
                m->ResetImage(t.id, Material::Layer::Runtime);
                CancelMaterialTweens(slot, t.id);
                error.clear();
                return true;
            }
        error = "解除する材質項目がありません: " + id;
        return false;
    }
    CancelMaterialTweens(slot, key);
    m->ResetParameter(key, Material::Layer::Runtime);
    error.clear();
    return true;
}
void ModelRendererComponent::CancelMaterialTweens(uint32_t slot, const std::string& id) {
    std::erase_if(materialTweens_, [&](const auto& t) {
        if (t.slot != slot || (!id.empty() && t.id != id))
            return false;
        materialTweenResults_[t.request] = TweenStatus::Cancelled;
        return true;
    });
    while (materialTweenResults_.size() > 256)
        materialTweenResults_.erase(materialTweenResults_.begin());
}
uint64_t ModelRendererComponent::TweenMaterial(uint32_t slot, const std::string& id,
                                               const ShaderParameterValue& from,
                                               const ShaderParameterValue& to, float duration,
                                               int easing, std::string& error) {
    auto m = EnsureRuntimeMaterial(slot, error);
    if (!m)
        return 0;
    if (!std::isfinite(duration) || duration < 0 || easing < 0 || easing > 3 ||
        from.type != to.type ||
        (from.type != ShaderParameterType::Float && from.type != ShaderParameterType::Float4) ||
        !std::all_of(to.floats.begin(), to.floats.end(),
                     [](float v) { return std::isfinite(v); })) {
        error = "材質の補間時間・型・値が不正です。";
        return 0;
    }
    const auto key = m->ParameterId(id);
    if (key.empty()) {
        error = "補間する材質項目が見つかりません: " + id;
        return 0;
    }
    if (!m->SetParameter(key, from, error, Material::Layer::Runtime))
        return 0;
    CancelMaterialTweens(slot, key);
    const auto request = nextMaterialTween_++;
    if (duration == 0) {
        m->SetParameter(key, to, error, Material::Layer::Runtime);
        materialTweenResults_[request] = TweenStatus::Completed;
    } else
        materialTweens_.push_back({request, slot, key, from, to, duration, 0, easing});
    return request;
}
ModelRendererComponent::TweenStatus ModelRendererComponent::MaterialTweenStatus(uint64_t id) const {
    for (const auto& t : materialTweens_)
        if (t.request == id)
            return TweenStatus::Running;
    auto p = materialTweenResults_.find(id);
    return p == materialTweenResults_.end() ? TweenStatus::Cancelled : p->second;
}
void ModelRendererComponent::TickMaterialTweens(float delta) {
    if (!std::isfinite(delta) || delta < 0)
        return;
    for (auto it = materialTweens_.begin(); it != materialTweens_.end();) {
        auto& t = *it;
        t.elapsed += delta;
        float p = std::clamp(t.elapsed / t.duration, 0.f, 1.f), a = p;
        if (t.easing == 1)
            a = p * p * (3 - 2 * p);
        if (t.easing == 2)
            a = p * p;
        if (t.easing == 3)
            a = 1 - (1 - p) * (1 - p);
        auto value = t.from;
        for (int k = 0; k < 4; ++k)
            value.floats[k] =
                static_cast<float>(static_cast<double>(t.from.floats[k]) +
                                   (static_cast<double>(t.to.floats[k]) - t.from.floats[k]) * a);
        std::string error;
        auto m = t.slot < runtimeMaterials_.size() ? runtimeMaterials_[t.slot] : nullptr;
        if (!m || !m->SetParameter(t.id, value, error, Material::Layer::Runtime)) {
            materialTweenResults_[t.request] = TweenStatus::Cancelled;
            it = materialTweens_.erase(it);
        } else if (p >= 1) {
            materialTweenResults_[t.request] = TweenStatus::Completed;
            it = materialTweens_.erase(it);
        } else
            ++it;
    }
    while (materialTweenResults_.size() > 256)
        materialTweenResults_.erase(materialTweenResults_.begin());
}

const std::vector<std::shared_ptr<Material>>& ModelRendererComponent::EffectiveMaterials() const {
    if (effectiveMaterialsDirty_) {
        effectiveMaterials_ = shaderMaterials_;
        for (size_t i = 0; i < effectiveMaterials_.size() && i < runtimeMaterials_.size(); ++i)
            if (runtimeMaterials_[i])
                effectiveMaterials_[i] = runtimeMaterials_[i];
        effectiveMaterialsDirty_ = false;
    }
    return effectiveMaterials_;
}

void ModelRendererComponent::CancelMaterialTween(uint64_t request){
    std::erase_if(materialTweens_,[&](const auto& tween){if(tween.request!=request)return false;materialTweenResults_[request]=TweenStatus::Cancelled;return true;});
}

void ModelRendererComponent::ClearRuntimeMaterial(uint32_t slot){
    if(slot>=shaderMaterials_.size())return;CancelMaterialTweens(slot);
    if(runtimeMaterialSuppressed_.size()<shaderMaterials_.size())runtimeMaterialSuppressed_.resize(shaderMaterials_.size());
    runtimeMaterialSuppressed_[slot]=true;if(slot<runtimeMaterials_.size())runtimeMaterials_[slot].reset();effectiveMaterialsDirty_=true;
}
