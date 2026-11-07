#pragma once

#include "CommonTypes.h"
#include "Model.h"
#include "AnimationPlayer.h"
#include "RendererComponent.h"
#include "MaterialAsset.h"
#include <map>

#include <memory>
#include <string>
#include <utility>
#include <vector>

class Material;

// GameObjectのTransformを使用して1つのOBJ／glTF／GLB Modelを描画するComponent。
// Modelの所有権も持つため、GameObject破棄時にGPUリソースも安全に解放される。
class ModelRendererComponent final : public RendererComponent {
public:
    ModelRendererComponent(
        std::shared_ptr<Model> model,
        int fallbackTextureHandle,
        std::string modelGuid = {},
        std::string fallbackTextureGuid = {});
    ~ModelRendererComponent() override;

    ModelRendererComponent(const ModelRendererComponent&) = delete;
    ModelRendererComponent& operator=(const ModelRendererComponent&) = delete;

    bool HasVertexDeformation() const;
    bool HasRayTracingUnsupportedMaterial() const;
    int GetRenderOrder() const override;
    void Render() override;
    void RenderShadow(const Matrix4x4& lightViewProjection) override;
    void RenderOutline();
    void Update(float deltaTime) override;

    const ModelPose* GetRenderPose() const {
        return hasAnimationPose_ ? &animationPose_ : nullptr;
    }
    Model* GetModel() const { return model_.get(); }
    const std::shared_ptr<Model>& GetSharedModel() const { return model_; }
    const std::string& GetModelGuid() const { return modelGuid_; }
    void SynchronizeModelImport();
    void SetModel(std::shared_ptr<Model> model, std::string modelGuid = {});

    int GetFallbackTextureHandle() const { return fallbackTextureHandle_; }
    const std::string& GetFallbackTextureGuid() const {
        return fallbackTextureGuid_;
    }
    void SetFallbackTextureHandle(int textureHandle) {
        fallbackTextureHandle_ = textureHandle;
        fallbackTextureGuid_.clear();
    }
    void SetFallbackTextureAsset(
        int textureHandle,
        std::string textureGuid) {
        fallbackTextureHandle_ = textureHandle;
        fallbackTextureGuid_ = std::move(textureGuid);
    }

    int GetMaterialTextureHandle(uint32_t materialIndex) const;
    const std::string& GetMaterialTextureGuid(uint32_t materialIndex) const;
    void SetMaterialTextureAsset(
        uint32_t materialIndex,
        int textureHandle,
        std::string textureGuid);
    void ClearMaterialTextureAsset(uint32_t materialIndex);

    int GetMaterialNormalTextureHandle(uint32_t materialIndex) const;
    const std::string& GetMaterialNormalTextureGuid(
        uint32_t materialIndex) const;
    void SetMaterialNormalTextureAsset(
        uint32_t materialIndex,
        int textureHandle,
        std::string textureGuid);
    void ClearMaterialNormalTextureAsset(uint32_t materialIndex);

    bool IsMaterialPbrOverridden(uint32_t materialIndex) const;
    float GetMaterialMetallic(uint32_t materialIndex) const;
    float GetMaterialRoughness(uint32_t materialIndex) const;
    void SetMaterialPbrOverridden(uint32_t materialIndex, bool overridden);
    void SetMaterialMetallic(uint32_t materialIndex, float metallic);
    void SetMaterialRoughness(uint32_t materialIndex, float roughness);

    bool IsMaterialUVTransformOverridden(uint32_t materialIndex) const;
    UVTransform& GetMaterialUVTransform(uint32_t materialIndex);
    const UVTransform& GetMaterialUVTransform(uint32_t materialIndex) const;
    void SetMaterialUVTransform(
        uint32_t materialIndex,
        const UVTransform& uvTransform);
    void SetMaterialUVTransformOverridden(
        uint32_t materialIndex,
        bool overridden);

    std::shared_ptr<Material> GetShaderMaterial(
        uint32_t materialIndex) const;
    void SetShaderMaterial(
        uint32_t materialIndex,
        std::shared_ptr<Material> material);
    void ClearShaderMaterial(uint32_t materialIndex);

    std::shared_ptr<Material> GetAuthoredShaderMaterial(uint32_t slot) const;
    std::shared_ptr<Material> EnsureRuntimeMaterial(uint32_t slot, std::string& error);
    void SetRuntimeMaterial(uint32_t slot, std::shared_ptr<Material> value);
    bool ResetRuntimeMaterial(uint32_t slot);
    void ClearRuntimeMaterial(uint32_t slot);
    bool SetRuntimeParameter(uint32_t slot, const std::string& id,
                             const ShaderParameterValue& value, std::string& error);
    bool SetRuntimeImage(uint32_t slot, const std::string& id, const std::string& guid, bool srgb,
                         std::string& error);
    bool ResetRuntimeParameter(uint32_t slot, const std::string& id, std::string& error);
    enum class TweenStatus {
        Running,
        Completed,
        Cancelled
    };
    uint64_t TweenMaterial(uint32_t slot, const std::string& id, const ShaderParameterValue& from,
                           const ShaderParameterValue& to, float duration, int easing,
                           std::string& error);
    TweenStatus MaterialTweenStatus(uint64_t id) const;
    void CancelMaterialTween(uint64_t request);
    void CancelMaterialTweens(uint32_t slot, const std::string& id = {});
    void TickMaterialTweens(float delta);
    Vector4& GetColor() { return color_; }
    const Vector4& GetColor() const { return color_; }
    void SetColor(const Vector4& color) { color_ = color; }

    UVTransform& GetUVTransform() { return uvTransform_; }
    const UVTransform& GetUVTransform() const { return uvTransform_; }
    void SetUVTransform(const UVTransform& uvTransform) {
        uvTransform_ = uvTransform;
    }

    bool IsLightingEnabled() const { return enableLighting_; }
    void SetLightingEnabled(bool enabled) { enableLighting_ = enabled; }
    bool IsFrustumCullingEnabled() const { return frustumCullingEnabled_; }
    void SetFrustumCullingEnabled(bool enabled) {
        frustumCullingEnabled_ = enabled;
    }

    // Simpler models to use from a distance. Sorted by distance, nearest first.
    struct LodLevel {
        std::string modelGuid;
        std::shared_ptr<Model> model;
        float distance = 0;
    };
    const std::vector<LodLevel>& GetLodLevels() const { return lodLevels_; }
    void SetLodLevels(std::vector<LodLevel> levels);

    // Everything two renderers must share to be drawn by one instanced call. Empty model
    // means this renderer cannot join a batch and draws itself.
    struct InstanceBatch {
        Model* model = nullptr;
        Vector4 color{};
        int textureHandle = -1;
        UVTransform uvTransform{};
        bool lighting = false;
        BlendMode blendMode = BlendMode::Normal;
        bool SameAs(const InstanceBatch& other) const;
    };
    // visible is false when the frustum test already rejected this renderer.
    InstanceBatch DescribeBatch(const Matrix4x4& worldMatrix, bool& visible);

    bool PlayAnimation(uint32_t animationIndex, bool restart = true);
    bool PlayAnimation(const std::string& animationName, bool restart = true);
    bool CrossFade(const std::string& clip, const AnimationPlayOptions& options,
                   std::string& error);
    bool CrossFade(const std::string& clip, std::string& error) {
        AnimationPlayOptions o;
        o.blendSeconds = initialAnimation_.blendSeconds;
        o.speed = initialAnimation_.speed;
        o.loop = initialAnimation_.loop;
        return CrossFade(clip, o, error);
    }
    bool BlendAnimation1D(const std::vector<AnimationBlendSample>& samples, float parameter,
                          const AnimationPlayOptions& options, std::string& error);
    void PauseAnimation() {
        animation_.Pause();
    }
    void ResumeAnimation() {
        animation_.Resume();
    }
    void StopAnimation();
    void SetAnimationTime(float seconds);
    uint32_t GetCurrentAnimationIndex() const {
        return animation_.ClipIndex();
    }
    const std::string& GetCurrentAnimationName() const {
        return animation_.ClipName();
    }
    float GetAnimationTime() const {
        return animation_.Time();
    }
    float GetCurrentAnimationDuration() const {
        return animation_.Duration();
    }
    bool IsAnimationPlaying() const {
        return animation_.Playing();
    }
    bool IsAnimationLooping() const {
        return animation_.Looping();
    }
    void SetAnimationLooping(bool loop) {
        animation_.SetLoop(loop);
    }
    float GetAnimationPlaybackSpeed() const {
        return animation_.Speed();
    }
    void SetAnimationPlaybackSpeed(float speed) {
        animation_.SetSpeed(speed);
    }
    const AnimationPlayer& GetAnimationPlayer() const {
        return animation_;
    }
    uint64_t GetAnimationRequestId() const {
        return animation_.RequestId();
    }
    const AnimationInitialSettings& GetAnimationInitialSettings() const {
        return initialAnimation_;
    }
    bool SetAnimationInitialSettings(const AnimationInitialSettings& settings, std::string& error,
                                     bool apply = true);
    const std::string& GetAnimationError() const {
        return animationError_;
    }
    void PreviewAnimation(float seconds);
    bool animationPreviewPlaying = false;
    AnimationPlayOptions animationPreviewOptions;
    std::string animationPreviewClip;
    std::vector<AnimationBlendSample> animationPreviewSamples{{"Idle", 0}, {"Walk", 2}, {"Run", 5}};
    float animationPreviewParameter = 0;

  private:
    const std::vector<std::shared_ptr<Material>>& EffectiveMaterials() const;
    mutable std::vector<std::shared_ptr<Material>> effectiveMaterials_;
    mutable bool effectiveMaterialsDirty_ = true;
    Model* ModelForDistance(const Matrix4x4& worldMatrix) const;
    bool HasMaterialOverrides() const;
    std::vector<LodLevel> lodLevels_;
    void ResetMaterialOverrides();
    void ResetAnimationState();
    void EvaluateCurrentAnimation();

    // AssetManagerのキャッシュを複数GameObjectで共有する。
    uint64_t modelImportRevision_ = 0;
    std::shared_ptr<Model> model_;
    std::string modelGuid_;
    int fallbackTextureHandle_ = -1;
    std::string fallbackTextureGuid_;
    std::vector<int> materialTextureHandles_;
    std::vector<std::string> materialTextureGuids_;
    std::vector<int> materialNormalTextureHandles_;
    std::vector<std::string> materialNormalTextureGuids_;
    std::vector<float> materialMetallicValues_;
    std::vector<float> materialRoughnessValues_;
    std::vector<uint8_t> materialPbrOverrideEnabled_;
    std::vector<UVTransform> materialUVTransforms_;
    std::vector<uint8_t> materialUVTransformEnabled_;
    std::vector<std::shared_ptr<Material>> shaderMaterials_, runtimeMaterials_;
    std::vector<uint8_t> runtimeMaterialSuppressed_;
    struct MaterialTween {
        uint64_t request = 0;
        uint32_t slot = 0;
        std::string id;
        ShaderParameterValue from, to;
        float duration = 0, elapsed = 0;
        int easing = 0;
    };
    std::vector<MaterialTween> materialTweens_;
    std::map<uint64_t, TweenStatus> materialTweenResults_;
    uint64_t nextMaterialTween_ = 1;
    Vector4 color_ = { 1.0f, 1.0f, 1.0f, 1.0f };
    UVTransform uvTransform_ = {
        { 1.0f, 1.0f }, 0.0f, { 0.0f, 0.0f }
    };
    bool enableLighting_ = true;
    bool frustumCullingEnabled_ = true;
    ModelPose animationPose_;
    AnimationPlayer animation_;
    AnimationInitialSettings initialAnimation_;
    std::string animationError_;
    bool hasAnimationPose_ = false;
};
