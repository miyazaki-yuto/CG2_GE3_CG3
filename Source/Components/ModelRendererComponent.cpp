#include "ModelRendererComponent.h"

#include "GameObject.h"
#include "Scene.h"
#include "Material.h"
#include "Model.h"

#include <algorithm>
#include <cmath>
#include <utility>

ModelRendererComponent::ModelRendererComponent(
    std::shared_ptr<Model> model,
    int fallbackTextureHandle,
    std::string modelGuid,
    std::string fallbackTextureGuid)
    : model_(std::move(model)),
      modelGuid_(std::move(modelGuid)),
      fallbackTextureHandle_(fallbackTextureHandle),
      fallbackTextureGuid_(std::move(fallbackTextureGuid)) {
    SetRenderOrder(kOpaqueRenderOrder);
    ResetMaterialOverrides();
    ResetAnimationState();
}

ModelRendererComponent::~ModelRendererComponent() = default;

void ModelRendererComponent::SetModel(
    std::shared_ptr<Model> model,
    std::string modelGuid) {
    model_ = std::move(model);
    modelGuid_ = std::move(modelGuid);
    ResetMaterialOverrides();
    ResetAnimationState();
}

void ModelRendererComponent::ResetAnimationState() {
    modelImportRevision_ = model_ ? model_->ImportRevision() : 0;
    animationPreviewPlaying = false;
    animationPreviewClip.clear();
    animation_.SetModel(model_.get());
    if (model_ && model_->GetAnimationCount()) {
        AnimationPlayOptions o;
        o.blendSeconds = 0;
        o.speed = initialAnimation_.speed;
        o.loop = initialAnimation_.clip.empty() ? model_->GetAnimation(0)->defaultLoop : initialAnimation_.loop;
        o.restart = true;
        const auto& clip =
            initialAnimation_.clip.empty() ? model_->GetAnimation(0)->name : initialAnimation_.clip;
        if (!animation_.CrossFade(clip, o, animationError_))
            animation_.Pause();
        if (!initialAnimation_.autoPlay)
            animation_.Pause();
    }
    animation_.ClearPendingEvents();
    EvaluateCurrentAnimation();
}
void ModelRendererComponent::SynchronizeModelImport() {
    if (model_ && modelImportRevision_ != model_->ImportRevision()) { effectiveMaterialsDirty_ = true; ResetAnimationState(); }
}
void ModelRendererComponent::EvaluateCurrentAnimation() {
    hasAnimationPose_ = animation_.HasPose();
    animationPose_ = animation_.Pose();
}
bool ModelRendererComponent::PlayAnimation(uint32_t index, bool restart) {
    const auto* clip = model_ ? model_->GetAnimation(index) : nullptr;
    return clip && PlayAnimation(clip->name, restart);
}
bool ModelRendererComponent::PlayAnimation(const std::string& name, bool restart) {
    AnimationPlayOptions o;
    o.blendSeconds = 0;
    o.loop = animation_.Looping();
    o.speed = animation_.Speed();
    o.restart = restart;
    bool ok = CrossFade(name, o, animationError_);
    if (ok && !animation_.Completed())
        animation_.Resume();
    return ok;
}
bool ModelRendererComponent::CrossFade(const std::string& name, const AnimationPlayOptions& options,
                                       std::string& error) {
    SynchronizeModelImport();
    if (!animation_.CrossFade(name, options, error)) {
        animationError_ = error;
        return false;
    }
    animationError_.clear();
    EvaluateCurrentAnimation();
    return true;
}
bool ModelRendererComponent::BlendAnimation1D(const std::vector<AnimationBlendSample>& samples,
                                              float parameter, const AnimationPlayOptions& options,
                                              std::string& error) {
    if (!animation_.Blend1D(samples, parameter, options, error)) {
        animationError_ = error;
        return false;
    }
    animationError_.clear();
    EvaluateCurrentAnimation();
    return true;
}
void ModelRendererComponent::StopAnimation() {
    animation_.Stop();
    animationPreviewPlaying = false;
    EvaluateCurrentAnimation();
}
void ModelRendererComponent::SetAnimationTime(float seconds) {
    animation_.SetTime(seconds);
    EvaluateCurrentAnimation();
}
bool ModelRendererComponent::SetAnimationInitialSettings(const AnimationInitialSettings& settings,
                                                         std::string& error, bool apply) {
    if (!settings.Validate(error))
        return false;
    if (model_ && !settings.clip.empty() && model_->FindAnimationIndex(settings.clip) < 0) {
        error = "初期アニメーションが見つかりません: " + settings.clip;
        return false;
    }
    initialAnimation_ = settings;
    if (apply && (!GetOwner() || !GetOwner()->GetScene()->IsRuntimeUpdateEnabled()))
        ResetAnimationState();
    return true;
}
void ModelRendererComponent::PreviewAnimation(float seconds) {
    SynchronizeModelImport();
    animation_.Tick(seconds);
    EvaluateCurrentAnimation();
}
void ModelRendererComponent::Update(float seconds) {
    SynchronizeModelImport();
    TickMaterialTweens(seconds);

    const auto events = animation_.Tick(seconds);
    EvaluateCurrentAnimation();
    auto* owner = GetOwner();
    if (!owner || !owner->GetScene())
        return;
    for (const auto& event : events)
        owner->GetScene()->QueueAnimationFinished(
            owner->GetId(), event.clip, event.requestId,
            event.kind == AnimationPlayer::Event::Kind::TransitionFinished);
}

void ModelRendererComponent::ResetMaterialOverrides() {
    effectiveMaterialsDirty_ = true;
    runtimeMaterials_.clear();
    runtimeMaterialSuppressed_.clear();
    materialTweens_.clear();
    materialTweenResults_.clear();

    const size_t materialCount = model_ != nullptr
        ? static_cast<size_t>(model_->GetMaterialCount())
        : 0;

    // Modelを交換するとMaterial数も変わる可能性があるため、
    // 全ての個別設定を新しいMaterial Slot数へ揃え直す。
    // -1と無効状態は「読み込んだModel本来の設定を使う」という意味になる。
    materialTextureHandles_.assign(materialCount, -1);
    materialTextureGuids_.assign(materialCount, {});
    materialNormalTextureHandles_.assign(materialCount, -1);
    materialNormalTextureGuids_.assign(materialCount, {});
    materialMetallicValues_.assign(materialCount, 0.0f);
    materialRoughnessValues_.assign(materialCount, 0.5f);
    materialPbrOverrideEnabled_.assign(materialCount, 0);
    materialUVTransforms_.assign(materialCount, {
        { 1.0f, 1.0f }, 0.0f, { 0.0f, 0.0f }
    });
    materialUVTransformEnabled_.assign(materialCount, 0);
    shaderMaterials_.assign(materialCount, {});
}

int ModelRendererComponent::GetMaterialTextureHandle(
    uint32_t materialIndex) const {
    return materialIndex < materialTextureHandles_.size()
        ? materialTextureHandles_[materialIndex]
        : -1;
}

const std::string& ModelRendererComponent::GetMaterialTextureGuid(
    uint32_t materialIndex) const {
    static const std::string emptyGuid;
    return materialIndex < materialTextureGuids_.size()
        ? materialTextureGuids_[materialIndex]
        : emptyGuid;
}

void ModelRendererComponent::SetMaterialTextureAsset(
    uint32_t materialIndex,
    int textureHandle,
    std::string textureGuid) {
    if (materialIndex >= materialTextureHandles_.size() || textureHandle < 0) {
        return;
    }
    materialTextureHandles_[materialIndex] = textureHandle;
    materialTextureGuids_[materialIndex] = std::move(textureGuid);
}

void ModelRendererComponent::ClearMaterialTextureAsset(
    uint32_t materialIndex) {
    if (materialIndex >= materialTextureHandles_.size()) {
        return;
    }
    // HandleとGUIDを両方消すことで、描画時はMTLのmap_Kdが再び選ばれる。
    materialTextureHandles_[materialIndex] = -1;
    materialTextureGuids_[materialIndex].clear();
}

int ModelRendererComponent::GetMaterialNormalTextureHandle(
    uint32_t materialIndex) const {
    return materialIndex < materialNormalTextureHandles_.size()
        ? materialNormalTextureHandles_[materialIndex]
        : -1;
}

const std::string& ModelRendererComponent::GetMaterialNormalTextureGuid(
    uint32_t materialIndex) const {
    static const std::string emptyGuid;
    return materialIndex < materialNormalTextureGuids_.size()
        ? materialNormalTextureGuids_[materialIndex]
        : emptyGuid;
}

void ModelRendererComponent::SetMaterialNormalTextureAsset(
    uint32_t materialIndex,
    int textureHandle,
    std::string textureGuid) {
    if (materialIndex >= materialNormalTextureHandles_.size() ||
        textureHandle < 0) {
        return;
    }
    materialNormalTextureHandles_[materialIndex] = textureHandle;
    materialNormalTextureGuids_[materialIndex] = std::move(textureGuid);
}

void ModelRendererComponent::ClearMaterialNormalTextureAsset(
    uint32_t materialIndex) {
    if (materialIndex >= materialNormalTextureHandles_.size()) {
        return;
    }
    // 上書きを外した後は、MTLのmap_Bump／bump／normを再び使用する。
    materialNormalTextureHandles_[materialIndex] = -1;
    materialNormalTextureGuids_[materialIndex].clear();
}

bool ModelRendererComponent::IsMaterialPbrOverridden(
    uint32_t materialIndex) const {
    return materialIndex < materialPbrOverrideEnabled_.size() &&
        materialPbrOverrideEnabled_[materialIndex] != 0;
}

float ModelRendererComponent::GetMaterialMetallic(
    uint32_t materialIndex) const {
    return materialIndex < materialMetallicValues_.size()
        ? materialMetallicValues_[materialIndex]
        : 0.0f;
}

float ModelRendererComponent::GetMaterialRoughness(
    uint32_t materialIndex) const {
    return materialIndex < materialRoughnessValues_.size()
        ? materialRoughnessValues_[materialIndex]
        : 0.5f;
}

void ModelRendererComponent::SetMaterialPbrOverridden(
    uint32_t materialIndex,
    bool overridden) {
    if (materialIndex >= materialPbrOverrideEnabled_.size()) {
        return;
    }
    if (overridden && materialPbrOverrideEnabled_[materialIndex] == 0 &&
        model_ != nullptr) {
        if (const ModelMaterial* material =
            model_->GetMaterial(materialIndex)) {
            materialMetallicValues_[materialIndex] = material->metallic;
            materialRoughnessValues_[materialIndex] = material->roughness;
        }
    }
    materialPbrOverrideEnabled_[materialIndex] = overridden ? 1 : 0;
}

void ModelRendererComponent::SetMaterialMetallic(
    uint32_t materialIndex,
    float metallic) {
    if (materialIndex < materialMetallicValues_.size()) {
        materialMetallicValues_[materialIndex] =
            (std::clamp)(metallic, 0.0f, 1.0f);
    }
}

void ModelRendererComponent::SetMaterialRoughness(
    uint32_t materialIndex,
    float roughness) {
    if (materialIndex < materialRoughnessValues_.size()) {
        materialRoughnessValues_[materialIndex] =
            (std::clamp)(roughness, 0.04f, 1.0f);
    }
}

bool ModelRendererComponent::IsMaterialUVTransformOverridden(
    uint32_t materialIndex) const {
    return materialIndex < materialUVTransformEnabled_.size() &&
        materialUVTransformEnabled_[materialIndex] != 0;
}

UVTransform& ModelRendererComponent::GetMaterialUVTransform(
    uint32_t materialIndex) {
    return materialUVTransforms_[materialIndex];
}

const UVTransform& ModelRendererComponent::GetMaterialUVTransform(
    uint32_t materialIndex) const {
    return materialUVTransforms_[materialIndex];
}

void ModelRendererComponent::SetMaterialUVTransform(
    uint32_t materialIndex,
    const UVTransform& uvTransform) {
    if (materialIndex >= materialUVTransforms_.size()) {
        return;
    }
    materialUVTransforms_[materialIndex] = uvTransform;
}

void ModelRendererComponent::SetMaterialUVTransformOverridden(
    uint32_t materialIndex,
    bool overridden) {
    if (materialIndex >= materialUVTransformEnabled_.size()) {
        return;
    }

    // 初めて個別UVをONにした瞬間は、全体UVの現在値から始める。
    // Identityへ急に戻して見た目が跳ねることを避け、そのまま微調整できるようにする。
    if (overridden && materialUVTransformEnabled_[materialIndex] == 0) {
        materialUVTransforms_[materialIndex] = uvTransform_;
    }
    materialUVTransformEnabled_[materialIndex] = overridden ? 1 : 0;
}

std::shared_ptr<Material> ModelRendererComponent::GetShaderMaterial(
    uint32_t materialIndex) const {
    if(materialIndex<runtimeMaterialSuppressed_.size()&&runtimeMaterialSuppressed_[materialIndex])return {};
    if (materialIndex < runtimeMaterials_.size() && runtimeMaterials_[materialIndex])
        return runtimeMaterials_[materialIndex];
    return materialIndex < shaderMaterials_.size()
        ? shaderMaterials_[materialIndex]
        : std::shared_ptr<Material>{};
}

void ModelRendererComponent::SetShaderMaterial(
    uint32_t materialIndex,
    std::shared_ptr<Material> material) {
    if (materialIndex < shaderMaterials_.size()) {
        CancelMaterialTweens(materialIndex);
        if (materialIndex < runtimeMaterials_.size())
            runtimeMaterials_[materialIndex].reset();
        shaderMaterials_[materialIndex] = std::move(material);
        effectiveMaterialsDirty_ = true;
    }
}

void ModelRendererComponent::ClearShaderMaterial(
    uint32_t materialIndex) {
    if (materialIndex < shaderMaterials_.size()) {
        CancelMaterialTweens(materialIndex);
        if (materialIndex < runtimeMaterials_.size())
            runtimeMaterials_[materialIndex].reset();
        shaderMaterials_[materialIndex].reset();
        effectiveMaterialsDirty_ = true;
    }
}

void ModelRendererComponent::Render() {
    SynchronizeModelImport();
    GameObject* owner = GetOwner();
    if (owner == nullptr || model_ == nullptr || fallbackTextureHandle_ < 0) {
        return;
    }

    const Matrix4x4 worldMatrix = owner->GetTransform().GetWorldMatrix();
    // Static bounds do not include the vertices moved by skinning. Avoid
    // accidentally culling an animated limb until dynamic bounds are added.
    if (frustumCullingEnabled_ && !hasAnimationPose_ && !HasVertexDeformation() &&
        !model_->IsVisible(worldMatrix)) {
        return;
    }

    // 描画座標はComponent内に重複保持せず、OwnerのTransformを唯一の情報源にする。
    // Materialごとの配列もModelへ渡し、各SubMeshを描く直前に対応Slotの値を選ばせる。
    Model* model = ModelForDistance(worldMatrix);
    if (model != model_.get() && model->GetMaterialCount() != model_->GetMaterialCount()) {
        // Slots of a differently built LOD mean something else, so it uses its own materials.
        model->Draw(worldMatrix, color_, fallbackTextureHandle_, uvTransform_, enableLighting_,
                    {}, {}, {}, {}, {}, {}, {}, {}, GetBlendMode(), nullptr);
        return;
    }
    model->Draw(worldMatrix, color_, fallbackTextureHandle_, uvTransform_, enableLighting_,
                materialTextureHandles_, materialNormalTextureHandles_, materialMetallicValues_,
                materialRoughnessValues_, materialPbrOverrideEnabled_, materialUVTransforms_,
                materialUVTransformEnabled_, EffectiveMaterials(), GetBlendMode(),
                hasAnimationPose_ ? &animationPose_ : nullptr);
}

void ModelRendererComponent::SetLodLevels(std::vector<LodLevel> levels) {
    std::stable_sort(levels.begin(), levels.end(), [](const LodLevel& a, const LodLevel& b) {
        return a.distance < b.distance;
    });
    lodLevels_ = std::move(levels);
}

Model* ModelRendererComponent::ModelForDistance(const Matrix4x4& worldMatrix) const {
    // A LOD has no bones to pose, so an animated model always draws at full detail.
    if (lodLevels_.empty() || hasAnimationPose_) {
        return model_.get();
    }
    const float distance = model_->DistanceToCamera(worldMatrix);
    Model* selected = model_.get();
    for (const LodLevel& level : lodLevels_) {
        if (level.model == nullptr || distance < level.distance) {
            break;
        }
        selected = level.model.get();
    }
    return selected;
}

bool ModelRendererComponent::HasMaterialOverrides() const {
    const auto isSet = [](int handle) { return handle >= 0; };
    const auto isOn = [](uint8_t flag) { return flag != 0; };
    return std::any_of(materialTextureHandles_.begin(), materialTextureHandles_.end(), isSet) ||
           std::any_of(materialNormalTextureHandles_.begin(), materialNormalTextureHandles_.end(), isSet) ||
           std::any_of(materialPbrOverrideEnabled_.begin(), materialPbrOverrideEnabled_.end(), isOn) ||
           std::any_of(materialUVTransformEnabled_.begin(), materialUVTransformEnabled_.end(), isOn) ||
           std::any_of(EffectiveMaterials().begin(), EffectiveMaterials().end(),
                       [](const auto& material) { return material != nullptr; });
}

ModelRendererComponent::InstanceBatch ModelRendererComponent::DescribeBatch(
    const Matrix4x4& worldMatrix, bool& visible) {
    InstanceBatch batch;
    visible = true;
    SynchronizeModelImport();
    if (model_ == nullptr || fallbackTextureHandle_ < 0 || hasAnimationPose_ ||
        model_->IsSkySphere() || color_.w < 1.0f || HasMaterialOverrides()) {
        return batch;
    }
    if (frustumCullingEnabled_ && !model_->IsVisible(worldMatrix)) {
        visible = false;
        return batch;
    }
    Model* model = ModelForDistance(worldMatrix);
    if (!model->IsOpaque()) {
        return batch;
    }
    batch.model = model;
    batch.color = color_;
    batch.textureHandle = fallbackTextureHandle_;
    batch.uvTransform = uvTransform_;
    batch.lighting = enableLighting_;
    batch.blendMode = GetBlendMode();
    return batch;
}

bool ModelRendererComponent::InstanceBatch::SameAs(const InstanceBatch& other) const {
    return model == other.model && color.x == other.color.x && color.y == other.color.y &&
           color.z == other.color.z && color.w == other.color.w &&
           textureHandle == other.textureHandle && lighting == other.lighting &&
           blendMode == other.blendMode && uvTransform.scale.x == other.uvTransform.scale.x &&
           uvTransform.scale.y == other.uvTransform.scale.y &&
           uvTransform.rotate == other.uvTransform.rotate &&
           uvTransform.translate.x == other.uvTransform.translate.x &&
           uvTransform.translate.y == other.uvTransform.translate.y;
}

void ModelRendererComponent::RenderOutline() {
    GameObject* owner = GetOwner();
    if (owner == nullptr || model_ == nullptr || model_->IsSkySphere()) {
        return;
    }
    model_->DrawOutline(
        owner->GetTransform().GetWorldMatrix(),
        hasAnimationPose_ ? &animationPose_ : nullptr);
}

void ModelRendererComponent::RenderShadow(
    const Matrix4x4& lightViewProjection) {
    GameObject* owner = GetOwner();
    if (owner == nullptr || model_ == nullptr || model_->IsSkySphere()) {
        return;
    }
    Model::ShadowMaterialContext context{&EffectiveMaterials(),
                                         &materialTextureHandles_,
                                         &materialUVTransforms_,
                                         &materialUVTransformEnabled_,
                                         color_,
                                         uvTransform_,
                                         fallbackTextureHandle_};
    model_->DrawShadow(owner->GetTransform().GetWorldMatrix(), lightViewProjection,
                       hasAnimationPose_ ? &animationPose_ : nullptr, &context);
}

bool ModelRendererComponent::HasVertexDeformation() const {
    for (const auto& m : EffectiveMaterials())
        if (m && m->Metadata().vertexDeformed)
            return true;
    return false;
}
int ModelRendererComponent::GetRenderOrder() const {
    int order = RendererComponent::GetRenderOrder();
    bool graph = false;
    for (const auto& m : EffectiveMaterials())
        if (m && m->Metadata().graph) {
            if (!graph) {
                order = m->Metadata().renderOrder;
                graph = true;
            } else
                order = (std::max)(order, m->Metadata().renderOrder);
        }
    if (GetOwner() && GetOwner()->GetScene() && GetOwner()->GetScene()->UsesHierarchyDrawOrder() &&
        !graph && model_ && !model_->IsSkySphere() && color_.w < 1.f &&
        GetBlendMode() != BlendMode::None && order < kTransparentRenderOrder)
        order = kTransparentRenderOrder;
    return order;
}

bool ModelRendererComponent::HasRayTracingUnsupportedMaterial() const {
    for (const auto& material : EffectiveMaterials())
        if (material) {
            const auto& metadata = material->Metadata();
            if (metadata.vertexDeformed || metadata.alphaClip || metadata.sceneRead)
                return true;
        }
    return false;
}
