#pragma once
#include "RenderDevice.h"
#include "PostEffectData.h"
#include "CommonTypes.h"
#include "VisualScriptJson.h"
#include <functional>
class Scene;
class CameraComponent;
class Graphics;
class Model;
class ModelRendererComponent;
struct ModelPose;
namespace Rendering {
using Json = VisualScriptJson::JsonValue;
struct RenderItem {
    uint64_t objectId = 0;
    Matrix4x4 world = MakeIdentity4x4();
    Vector4 color{1, 1, 1, 1};
    std::shared_ptr<Model> model;
    const ModelRendererComponent* source = nullptr;
    const ModelPose* pose = nullptr;
};
struct RenderScene {
    Scene* source = nullptr;
    std::vector<RenderItem> models, staticModels;
    std::vector<std::pair<uint32_t, DirectionalLight>> directionalLights;
    std::vector<std::pair<uint32_t, PointLight>> pointLights;
    std::vector<std::pair<uint32_t, SpotLight>> spotLights;
    uint32_t skippedAnimated = 0;
};
struct RenderView {
    enum class Kind {
        EditorScene,
        Game,
        Thumbnail,
        Legacy,
        MaterialPreview
    };
    Kind kind = Kind::Game;
    std::string key = "main", previewFeature;
    uint32_t width = 1, height = 1;
    Vector3 cameraPosition{};
    Matrix4x4 viewProjection = MakeIdentity4x4();
    float nearClip = .1f, farClip = 1000;
    bool orthographic = false;
    RenderScene scene;
    const CameraComponent* camera = nullptr;
    Graphics* graphics = nullptr;
    bool postOnly = false, grid = false;
    std::shared_ptr<RenderTexture> color, depth;
    Microsoft::WRL::ComPtr<ID3D12Resource> targetNative;
    D3D12_RESOURCE_STATES targetInitial = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                          targetFinal = D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
    ResourceId colorId = InvalidResource, depthId = InvalidResource, targetId = InvalidResource,
               shadowsId = InvalidResource;
    std::vector<std::pair<ResourceId, std::shared_ptr<RenderTexture>>> tracked;
    ResourceId Import(RenderGraph& graph, const std::shared_ptr<RenderTexture>& texture,
                      D3D12_RESOURCE_STATES final, bool initialized = false);
    DXGI_FORMAT targetFormat = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    std::function<void()> bindTarget, drawOpaque, drawTransparent, drawToneMapping, drawUI;
};
struct FeatureParameter {
    std::string name, label;
    double value = 0, minimum = 0, maximum = 1;
    bool integer = false;
};
struct FeatureDescription {
    std::string id, name;
    bool enabled = true;
    std::vector<FeatureParameter> parameters;
    bool requiresRayTracing = false;
};
struct FeatureSettings {
    bool enabled = true;
    PostScope postScope = PostScope::Scene;
    bool postScopeOverride = false;
    float postWeight = 1;
    std::string postInstance;
    std::shared_ptr<RenderTexture> postOriginal;
    ResourceId postOriginalId = InvalidResource;
    std::map<std::string, double> parameters;
    double Number(const std::string& key, double fallback = 0) const {
        auto i = parameters.find(key);
        return i == parameters.end() ? fallback : i->second;
    }
};
class IRenderFeature {
  public:
    virtual ~IRenderFeature() = default;
    virtual bool EditorPreviewOnly() const {
        return false;
    }
    virtual bool IsScreenEffect() const {
        return false;
    }
    virtual FeatureDescription Describe() const = 0;
    virtual void Initialize(RenderDevice&) {
    }
    virtual void Resize(RenderDevice&, const RenderView&) {
    }
    virtual void Build(RenderDevice&, RenderGraph&, RenderView&, const FeatureSettings&) = 0;
    virtual void Disabled(RenderDevice&, const RenderView&) {
    }
};
struct FeatureStatus {
    std::string id, name, message;
    bool requested = false, available = true;
};
class RenderPipeline {
  public:
    RenderPipeline();
    ~RenderPipeline();
    void Initialize(DirectXCommon* dx, ShaderManager* shaders);
    bool RegisterFeature(std::unique_ptr<IRenderFeature> feature, std::string* error = nullptr);
    bool HasFeature(const std::string& id) const;
    bool ReplaceFeature(std::unique_ptr<IRenderFeature> feature, std::string& error);
    void ReportAssetError(const std::string& error) {
        assetErrors_.push_back(error);
    }
    bool RemoveFeature(const std::string& id, std::string& error);
    bool Render(RenderView& view, std::string& error);
    void BeginFrame();
    RenderDevice& Device() {
        return device_;
    }
    const RenderDevice& Device() const {
        return device_;
    }
    const std::vector<FeatureStatus>& Status() const {
        return status_;
    }
    const std::vector<PassStatistics>& Statistics() const {
        return statistics_;
    }
    const std::string& LastError() const {
        return error_;
    }
    FeatureSettings Settings(const std::string& id, const CameraComponent* camera = nullptr) const;
    bool SetEnabled(const std::string& id, bool enabled, std::string& error);
    bool SetParameter(const std::string& id, const std::string& name, double value,
                      std::string& error);
    bool LoadSettings(const std::string& path, std::string& error);
    bool SaveSettings(std::string& error);
    bool SettingsDirty() const;
    static bool ValidateSettings(const std::string& text, std::string& error,
                                 bool cameraOverrides = false);
    bool LoadSettingsJson(const std::string& text, std::string& error);
    std::string SettingsJson() const;
    void DrawEditor(bool locked = false);
    bool DrawCameraSettings(CameraComponent& camera);
    void SelectPreview(const std::string& resource, uint32_t layer = 0) {
        previewName_ = resource;
        previewLayer_ = layer;
    }
    std::shared_ptr<RenderTexture> PreviewTexture() const {
        return previewTexture_;
    }

  private:
    struct TimingBatch {
        Microsoft::WRL::ComPtr<ID3D12QueryHeap> queries;
        Microsoft::WRL::ComPtr<ID3D12Resource> readback;
        uint64_t fence = 0;
        std::vector<PassStatistics> passes;
    };
    RenderDevice device_;
    std::vector<std::unique_ptr<IRenderFeature>> features_;
    std::vector<FeatureStatus> status_;
    std::vector<std::string> assetErrors_;
    std::vector<PassStatistics> statistics_;
    std::vector<TimingBatch> timings_;
    std::map<std::string, double> gpuTimes_;
    Json settings_;
    std::string settingsPath_ = "Resources/RenderPipeline.json", saved_, disk_, error_,
                settingsError_;
    bool initialized_ = false, diskKnown_ = false, rendering_ = false;
    std::map<std::string, std::pair<uint32_t, uint32_t>> sizes_;
    std::string previewName_;
    uint32_t previewLayer_ = 0;
    std::shared_ptr<RenderTexture> previewTexture_;
    Graphics* lastGraphics_ = nullptr;
    void BuildPreview(RenderGraph& graph, RenderView& view);
    bool DrawParameters(const FeatureDescription& description, Json& value);
};
using RenderFeatureFactory = std::function<std::unique_ptr<IRenderFeature>()>;
bool RegisterFeatureFactory(RenderFeatureFactory factory);
void RegisterBuiltinFeatures(RenderPipeline& renderer);
} // namespace Rendering

// Place in a .cpp compiled into the game project. Static modules require a rebuild.
#define CG2_RENDER_JOIN_IMPL(a, b) a##b
#define CG2_RENDER_JOIN(a, b) CG2_RENDER_JOIN_IMPL(a, b)
#define CG2_RENDER_FEATURE(Type)                                                                   \
    namespace {                                                                                    \
    [[maybe_unused]] const bool CG2_RENDER_JOIN(cg2RenderFeature_, __LINE__) =                     \
        ::Rendering::RegisterFeatureFactory([] { return std::make_unique<Type>(); });              \
    }
