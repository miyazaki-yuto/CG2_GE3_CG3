#include "PostEffectPlayer.h"
#include "PostEffectService.h"
#include "AssetManager.h"
#include "ShaderManager.h"
#include "Scene.h"
#include "RenderPipeline.h"
#include "ShaderGraphPostFeature.h"
#include "DirectXCommon.h"
#include "CameraComponent.h"
#include "Graphics.h"
#include "Model.h"
#include "TextureManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cstring>
#include <set>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace Rendering {
namespace {
std::vector<RenderFeatureFactory>& Factories() {
    static std::vector<RenderFeatureFactory> values;
    return values;
}
Json Object() {
    Json v;
    v.type = Json::Type::Object;
    return v;
}
Json Number(double n) {
    Json v;
    v.type = Json::Type::Number;
    v.number = n;
    return v;
}
Json Boolean(bool b) {
    Json v;
    v.type = Json::Type::Boolean;
    v.boolean = b;
    return v;
}
Json Default(const FeatureDescription& d) {
    auto v = Object(), p = Object();
    v.object["enabled"] = Boolean(d.enabled);
    for (const auto& f : d.parameters)
        p.object[f.name] = Number(f.value);
    v.object["parameters"] = p;
    return v;
}
void Overlay(FeatureSettings& target, const Json* value) {
    if (!value)
        return;
    if (const auto* enabled = value->Find("enabled"))
        target.enabled = enabled->boolean;
    if (const auto* p = value->Find("parameters"))
        for (const auto& [name, f] : p->object)
            target.parameters[name] = f.number;
}
} // namespace
ResourceId RenderView::Import(RenderGraph& graph, const std::shared_ptr<RenderTexture>& t,
                              D3D12_RESOURCE_STATES final, bool initialized) {
    auto id = graph.Import({t->name, t->native, t->state, final, initialized});
    tracked.push_back({id, t});
    return id;
}
bool RegisterFeatureFactory(RenderFeatureFactory factory) {
    if (!factory)
        return false;
    Factories().push_back(std::move(factory));
    return true;
}
RenderPipeline::RenderPipeline() {
    settings_ = Object();
    settings_.object["version"] = Number(1);
    settings_.object["features"] = Object();
}
RenderPipeline::~RenderPipeline() = default;
void RenderPipeline::Initialize(DirectXCommon* dx, ShaderManager* shaders) {
    device_.Initialize(dx, shaders);
    initialized_ = true;
    for (auto& feature : features_)
        feature->Initialize(device_);
    RegisterBuiltinFeatures(*this);
    for (const auto& factory : Factories()) {
        std::string error;
        if (!RegisterFeature(factory(), &error))
            throw std::runtime_error(error);
    }
    std::error_code ec;
    if (std::filesystem::exists(settingsPath_, ec)) {
        std::string ignored;
        LoadSettings(settingsPath_, ignored);
    }
    LoadShaderGraphPostFeatures(*this);
    saved_ = SettingsJson();
}
bool RenderPipeline::RegisterFeature(std::unique_ptr<IRenderFeature> feature, std::string* error) {
    const auto fail = [&](const std::string& text) {
        if (error)
            *error = text;
        return false;
    };
    if (rendering_)
        return fail("Cannot modify features while recording a view.");
    if (!feature)
        return fail("Render feature is null.");
    const auto d = feature->Describe();
    if (d.id.empty() || d.name.empty())
        return fail("Render feature needs an ID and name.");
    for (const auto& f : features_)
        if (f->Describe().id == d.id)
            return fail("Duplicate render feature: " + d.id);
    try {
        if (initialized_)
            feature->Initialize(device_);
        features_.push_back(std::move(feature));
        if (error)
            error->clear();
        return true;
    } catch (const std::exception& e) {
        return fail(e.what());
    }
}
bool RenderPipeline::RemoveFeature(const std::string& id, std::string& error) {
    if (rendering_) {
        error = "Cannot remove a feature while recording.";
        return false;
    }
    auto it = std::find_if(features_.begin(), features_.end(),
                           [&](const auto& f) { return f->Describe().id == id; });
    if (it == features_.end()) {
        error = "Unknown feature: " + id;
        return false;
    }
    if (device_.dx)
        device_.dx->WaitForGpu();
    features_.erase(it);
    error.clear();
    return true;
}
FeatureSettings RenderPipeline::Settings(const std::string& id,
                                         const CameraComponent* camera) const {
    FeatureSettings result;
    auto found = std::find_if(features_.begin(), features_.end(),
                              [&](const auto& f) { return f->Describe().id == id; });
    if (found == features_.end()) {
        result.enabled = false;
        return result;
    }
    const auto d = (*found)->Describe();
    result.enabled = d.enabled;
    for (const auto& p : d.parameters)
        result.parameters[p.name] = p.value;
    const auto* all = settings_.Find("features");
    Overlay(result, all ? all->Find(id) : nullptr);
    if (camera) {
        Json overrides;
        std::string error;
        if (VisualScriptJson::JsonParser(camera->GetRenderFeatureOverrides())
                .Parse(overrides, error))
            Overlay(result, overrides.Find(id));
    }
    for (const auto& p : d.parameters) {
        auto& value = result.parameters[p.name];
        value = (std::clamp)(value, p.minimum, p.maximum);
        if (p.integer)
            value = std::round(value);
    }
    return result;
}
bool RenderPipeline::SetEnabled(const std::string& id, bool enabled, std::string& error) {
    if (id.starts_with("Engine.Core.") && !enabled) {
        error = "Core render stages cannot be disabled through settings.";
        return false;
    }
    for (const auto& f : features_)
        if (f->Describe().id == id) {
            auto& values = settings_.object["features"].object;
            auto [it, inserted] = values.try_emplace(id, Default(f->Describe()));
            (void)inserted;
            it->second.object["enabled"] = Boolean(enabled);
            error.clear();
            return true;
        }
    error = "Unknown feature: " + id;
    return false;
}
bool RenderPipeline::SetParameter(const std::string& id, const std::string& name, double value,
                                  std::string& error) {
    for (const auto& f : features_)
        if (f->Describe().id == id)
            for (const auto& p : f->Describe().parameters)
                if (p.name == name) {
                    if (!std::isfinite(value) || value < p.minimum || value > p.maximum ||
                        (p.integer && std::round(value) != value)) {
                        error = "Feature parameter is outside its range: " + name;
                        return false;
                    }
                    auto& all = settings_.object["features"].object;
                    auto [it, inserted] = all.try_emplace(id, Default(f->Describe()));
                    (void)inserted;
                    auto& parameters = it->second.object["parameters"];
                    parameters.type = Json::Type::Object;
                    parameters.object[name] = Number(value);
                    error.clear();
                    return true;
                }
    error = "Unknown feature parameter: " + id + "/" + name;
    return false;
}
bool RenderPipeline::ValidateSettings(const std::string& text, std::string& error, bool overrides) {
    Json root;
    if (!VisualScriptJson::JsonParser(text).Parse(root, error))
        return false;
    const auto fail = [&](const std::string& message) {
        error = message;
        return false;
    };
    if (root.type != Json::Type::Object)
        return fail("Render settings must be an object.");
    const Json* features = &root;
    if (!overrides) {
        const auto* version = root.Find("version");
        features = root.Find("features");
        if (root.object.size() != 2 || !version || version->type != Json::Type::Number ||
            version->number != 1 || !features)
            return fail("Invalid render settings version/fields.");
    }
    if (features->type != Json::Type::Object || features->object.size() > 128)
        return fail("Invalid render feature map.");
    for (const auto& [id, f] : features->object) {
        if (id.empty() || id.size() > 128 || f.type != Json::Type::Object)
            return fail("Invalid render feature ID.");
        for (const auto& [key, value] : f.object) {
            if (key == "enabled") {
                if (id.starts_with("Engine.Core.") && value.type == Json::Type::Boolean &&
                    !value.boolean)
                    return fail("Core render stages cannot be disabled through settings.");
                if (value.type != Json::Type::Boolean)
                    return fail("Feature enabled must be boolean.");
            } else if (key == "parameters") {
                if (value.type != Json::Type::Object || value.object.size() > 64)
                    return fail("Invalid feature parameter map.");
                for (const auto& [name, n] : value.object)
                    if (name.empty() || name.size() > 128 || n.type != Json::Type::Number ||
                        !std::isfinite(n.number))
                        return fail("Invalid numeric feature parameter.");
            } else
                return fail("Unknown render settings field: " + key);
        }
    }
    error.clear();
    return true;
}
bool RenderPipeline::LoadSettingsJson(const std::string& text, std::string& error) {
    if (!ValidateSettings(text, error))
        return false;
    Json next;
    if (!VisualScriptJson::JsonParser(text).Parse(next, error))
        return false;
    for (const auto& f : features_) {
        const auto d = f->Describe();
        const auto* configured = next.Find("features")->Find(d.id);
        if (!configured)
            continue;
        if (const auto* values = configured->Find("parameters"))
            for (const auto& p : d.parameters)
                if (const auto* value = values->Find(p.name);
                    value && (value->number < p.minimum || value->number > p.maximum ||
                              (p.integer && std::round(value->number) != value->number))) {
                    error = "Feature parameter out of range: " + d.id + "/" + p.name;
                    return false;
                }
    }
    settings_ = std::move(next);
    error.clear();
    return true;
}
std::string RenderPipeline::SettingsJson() const {
    return VisualScriptJson::Dump(settings_, true) + "\n";
}
bool RenderPipeline::SettingsDirty() const {
    return SettingsJson() != saved_;
}
bool RenderPipeline::LoadSettings(const std::string& path, std::string& error) {
    std::string text;
    if (!VisualScriptAuthoring::ReadText(path, text, error) || !LoadSettingsJson(text, error)) {
        settingsError_ = error;
        return false;
    }
    settingsPath_ = path;
    saved_ = SettingsJson();
    disk_ = text;
    diskKnown_ = true;
    settingsError_.clear();
    error_.clear();
    return true;
}
bool RenderPipeline::SaveSettings(std::string& error) {
    std::string current, ignored;
    std::error_code ec;
    const bool exists = std::filesystem::exists(settingsPath_, ec);
    if (ec ||
        (exists && (!VisualScriptAuthoring::ReadText(settingsPath_, current, ignored) ||
                    !diskKnown_ || current != disk_)) ||
        (!exists && diskKnown_)) {
        error = "描画設定が外部で変更されています。再読み込みか別名での退避を行ってください。";
        return false;
    }
    const auto text = SettingsJson();
    if (!VisualScriptAuthoring::WriteText(settingsPath_, text, error))
        return false;
    disk_ = text;
    saved_ = text;
    diskKnown_ = true;
    return true;
}
void RenderPipeline::BeginFrame() {
    if (auto* assets = device_.legacyShaders ? device_.legacyShaders->Assets() : nullptr)
        assets->Effects().InstallAssets();
    device_.resources.Collect();
    UINT64 frequency = 0;
    device_.dx->GetCommandQueue()->GetTimestampFrequency(&frequency);
    for (auto& batch : timings_)
        if (batch.fence && batch.fence <= device_.dx->GetCompletedFenceValue()) {
            void* data = nullptr;
            D3D12_RANGE range{0, batch.passes.size() * 16};
            if (frequency && SUCCEEDED(batch.readback->Map(0, &range, &data))) {
                auto* values = static_cast<const uint64_t*>(data);
                for (size_t i = 0; i < batch.passes.size(); ++i)
                    gpuTimes_[batch.passes[i].name] =
                        static_cast<double>(values[i * 2 + 1] - values[i * 2]) * 1000. /
                        static_cast<double>(frequency);
                D3D12_RANGE written{};
                batch.readback->Unmap(0, &written);
            }
            batch.fence = 0;
            batch.passes.clear();
        }
}
bool RenderPipeline::Render(RenderView& view, std::string& error) {
    if (!initialized_ || rendering_) {
        error = "Render pipeline is not ready or is already executing.";
        return false;
    }
    lastGraphics_ = view.graphics;
    rendering_ = true;
    struct Guard {
        bool& flag;
        ~Guard() {
            flag = false;
        }
    } guard{rendering_};
    auto* frameDevice = device_.dx;
    struct FrameGuard {
        DirectXCommon* dx;
        std::array<float, 4> camera, size;
        ~FrameGuard() {
            std::copy(camera.begin(), camera.end(), dx->shaderCamera);
            std::copy(size.begin(), size.end(), dx->shaderViewSize);
        }
    } frameGuard{frameDevice,
                 {frameDevice->shaderCamera[0], frameDevice->shaderCamera[1],
                  frameDevice->shaderCamera[2], frameDevice->shaderCamera[3]},
                 {frameDevice->shaderViewSize[0], frameDevice->shaderViewSize[1],
                  frameDevice->shaderViewSize[2], frameDevice->shaderViewSize[3]}};
    frameDevice->shaderCamera[0] = view.cameraPosition.x;
    frameDevice->shaderCamera[1] = view.cameraPosition.y;
    frameDevice->shaderCamera[2] = view.cameraPosition.z;
    frameDevice->shaderViewSize[0] = static_cast<float>(view.width);
    frameDevice->shaderViewSize[1] = static_cast<float>(view.height);
    frameDevice->shaderViewSize[2] = view.color ? static_cast<float>(view.color->desc.width) : 1;
    frameDevice->shaderViewSize[3] = view.color ? static_cast<float>(view.color->desc.height) : 1;
    RenderGraph graph;
    status_.clear();
    view.tracked.clear();
    try {
        view.colorId = view.Import(graph, view.color, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE,
                                   view.postOnly);
        view.depthId =
            view.Import(graph, view.depth, D3D12_RESOURCE_STATE_DEPTH_WRITE, view.postOnly);
        view.targetId = graph.Import(
            {"FinalTarget", view.targetNative, view.targetInitial, view.targetFinal, false});
        view.shadowsId = graph.Token("StandardShadows", true);
        for (auto& feature : features_) {
            auto d = feature->Describe();
            if (view.kind == RenderView::Kind::MaterialPreview &&
                !d.id.starts_with("Engine.Core.") && d.id != view.previewFeature)
                continue;
            if (feature->EditorPreviewOnly() && view.kind != RenderView::Kind::MaterialPreview)
                continue;
            auto settings = Settings(d.id, view.camera);
            if (view.kind == RenderView::Kind::MaterialPreview && d.id == view.previewFeature)
                settings.enabled = true;
            FeatureStatus status{d.id, d.name, "", settings.enabled, true};
            if (d.requiresRayTracing &&
                device_.capabilities.rayTracing == D3D12_RAYTRACING_TIER_NOT_SUPPORTED) {
                status.available = false;
                status.message = "GPUはDXRに対応していません。通常描画を使用します。";
            }
            if (!settings.enabled || !status.available)
                feature->Disabled(device_, view);
            else {
                const auto key = d.id + "/" + view.key;
                const auto size = std::pair(view.width, view.height);
                if (!sizes_.contains(key) || sizes_[key] != size) {
                    feature->Resize(device_, view);
                    sizes_[key] = size;
                }
                auto before = graph;
                const auto tracked = view.tracked.size();
                try {
                    feature->Build(device_, graph, view, settings);
                } catch (const std::exception& failure) {
                    graph = std::move(before);
                    view.tracked.resize(tracked);
                    status.available = false;
                    status.message = failure.what();
                    feature->Disabled(device_, view);
                }
            }
            status_.push_back(std::move(status));
        }
        if (view.scene.source && view.scene.source->HasPostEffects()) {
            auto previous = graph;
            const auto count = view.tracked.size();
            try {
                view.scene.source->PostEffects().Build(graph, view);
            } catch (const std::exception& failure) {
                graph = std::move(previous);
                view.tracked.resize(count);
                status_.push_back(
                    {"Runtime.PostEffects", "一時的な画面効果", failure.what(), true, false});
            }
        }
        try {
            BuildPreview(graph, view);
        } catch (const std::exception& diagnostic) {
            error_ = diagnostic.what();
        }
        if (!graph.Compile(error)) {
            error_ = error;
            return false;
        }
        TimingBatch* timing = nullptr;
        if (device_.capabilities.timestamps && !graph.Order().empty()) {
            auto free = std::find_if(timings_.begin(), timings_.end(),
                                     [](const auto& t) { return !t.fence; });
            if (free != timings_.end())
                timing = &*free;
            else if (timings_.size() < 8) {
                TimingBatch next;
                D3D12_QUERY_HEAP_DESC desc{};
                desc.Count = 512;
                desc.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP;
                if (SUCCEEDED(device_.dx->GetDevice()->CreateQueryHeap(
                        &desc, IID_PPV_ARGS(&next.queries)))) {
                    next.readback = device_.resources.Buffer(512 * 8, D3D12_RESOURCE_FLAG_NONE,
                                                             D3D12_RESOURCE_STATE_COPY_DEST,
                                                             D3D12_HEAP_TYPE_READBACK);
                    timings_.push_back(std::move(next));
                    timing = &timings_.back();
                }
            }
        }
        const bool success = graph.Execute(device_.dx->GetCommandList(), error,
                                           timing ? timing->queries.Get() : nullptr,
                                           timing ? timing->readback.Get() : nullptr);
        statistics_ = graph.Statistics();
        for (auto& p : statistics_)
            if (gpuTimes_.contains(p.name))
                p.gpuMilliseconds = gpuTimes_[p.name];
        if (timing) {
            timing->passes = success ? statistics_ : std::vector<PassStatistics>{};
            timing->fence = device_.dx->GetLastSubmittedFenceValue() + 1;
        }
        for (const auto& [id, t] : view.tracked)
            t->state = graph.Resources()[id].final;
        for (const auto& item : view.scene.models)
            if (item.model) {
                device_.resources.Retire(item.model->GetVertexResource());
                device_.resources.Retire(item.model->GetIndexResource());
            }
        for (const auto& resource : graph.Resources())
            if (resource.native && resource.native.Get() != view.targetNative.Get())
                device_.resources.Retire(resource.native);
        if (!success) {
            error_ = error;
            return false;
        }
        error_.clear();
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error_ = error = e.what();
        return false;
    }
}
bool RenderPipeline::DrawParameters(const FeatureDescription& d, Json& value) {
#ifdef USE_IMGUI
    bool changed = false;
    auto& params = value.object["parameters"];
    params.type = Json::Type::Object;
    for (const auto& p : d.parameters) {
        float n = static_cast<float>(params.Find(p.name) ? params.Find(p.name)->number : p.value);
        if (ImGui::DragFloat((p.label + "###" + p.name).c_str(), &n, p.integer ? 1.f : 0.01f,
                             static_cast<float>(p.minimum), static_cast<float>(p.maximum),
                             p.integer ? "%.0f" : "%.3f", ImGuiSliderFlags_AlwaysClamp)) {
            params.object[p.name] = Number(p.integer ? std::round(n) : n);
            changed = true;
        }
    }
    return changed;
#else
    (void)d;
    (void)value;
    return false;
#endif
}
void RenderPipeline::DrawEditor(bool locked) {
#ifdef USE_IMGUI
    if (ImGui::Begin("描画機能###Render Features")) {
        ImGui::Text("DXR: %s / PSO: %zu",
                    device_.capabilities.rayTracing == D3D12_RAYTRACING_TIER_NOT_SUPPORTED
                        ? "非対応"
                        : "対応",
                    device_.pipelines.Count());
        ImGui::Text("Feature画像: %.1f / %.1f MiB", device_.resources.Bytes() / 1048576.,
                    device_.resources.Budget() / 1048576.);
        ImGui::BeginDisabled(locked);
        if (ImGui::Button("設定を保存###SaveRenderFeatures"))
            SaveSettings(error_);
        ImGui::SameLine();
        if (ImGui::Button("設定を再読み込み###ReloadRenderFeatures"))
            LoadSettings(settingsPath_, error_);
        ImGui::EndDisabled();
        if (SettingsDirty())
            ImGui::TextUnformatted("● 描画設定に未保存の変更があります。");
        if (!error_.empty())
            ImGui::TextWrapped("%s", error_.c_str());
        if (!settingsError_.empty())
            ImGui::TextWrapped("設定ファイル: %s", settingsError_.c_str());
        for (const auto& error : assetErrors_)
            ImGui::TextWrapped("%s", error.c_str());
        for (const auto& feature : features_) {
            const auto d = feature->Describe();
            if (d.id.starts_with("Engine.Core.") || feature->EditorPreviewOnly())
                continue;
            ImGui::PushID(d.id.c_str());
            const auto effective = Settings(d.id);
            bool enabled = effective.enabled;
            if (ImGui::Checkbox(d.name.c_str(), &enabled)) {
                std::string ignored;
                SetEnabled(d.id, enabled, ignored);
            }
            auto& all = settings_.object["features"].object;
            if (enabled) {
                auto value = all.contains(d.id) ? all[d.id] : Default(d);
                if (DrawParameters(d, value))
                    all[d.id] = std::move(value);
            }
            for (const auto& status : status_)
                if (status.id == d.id && !status.message.empty())
                    ImGui::TextWrapped("%s", status.message.c_str());
            ImGui::PopID();
        }
        if (ImGui::CollapsingHeader("実行順序・時間###RenderPasses",
                                    ImGuiTreeNodeFlags_DefaultOpen))
            for (const auto& p : statistics_) {
                if (p.gpuMilliseconds >= 0)
                    ImGui::Text("%s : GPU %.3f ms / CPU %.3f ms", p.name.c_str(), p.gpuMilliseconds,
                                p.cpuMilliseconds);
                else
                    ImGui::Text("%s : GPU 計測待ち / CPU %.3f ms", p.name.c_str(),
                                p.cpuMilliseconds);
            }
        if (ImGui::CollapsingHeader("シェーダーの診断###RenderShaders"))
            for (const auto& [key, p] : device_.shaders.Diagnostics()) {
                ImGui::TextWrapped("%s (世代 %llu)", key.c_str(),
                                   static_cast<unsigned long long>(p.generation));
                if (!p.error.empty())
                    ImGui::TextWrapped("%s", p.error.c_str());
            }
        if (ImGui::CollapsingHeader("画像・バッファ###RenderResources")) {
            for (const auto& [name, t] : device_.resources.Textures())
                if (!name.starts_with("DebugPreview")) {
                    if (ImGui::Selectable(name.c_str(), previewName_ == name))
                        SelectPreview(name);
                    ImGui::TextDisabled("%u x %u x %u / %.2f MiB", t->desc.width, t->desc.height,
                                        t->desc.layers, t->bytes / 1048576.);
                }
            if (!previewName_.empty()) {
                int layer = static_cast<int>(previewLayer_);
                if (ImGui::InputInt("配列レイヤー###PreviewLayer", &layer))
                    previewLayer_ = static_cast<uint32_t>((std::max)(layer, 0));
                if (previewTexture_ && lastGraphics_) {
                    auto* textures = lastGraphics_->GetTextureManager();
                    const auto slot = textures->ReserveFeatureSrv();
                    device_.dx->GetDevice()->CopyDescriptorsSimple(
                        1, textures->GetFeatureSrvCPU(slot), previewTexture_->srvCPU,
                        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
                    ImGui::Image(static_cast<ImTextureID>(
                                     static_cast<uintptr_t>(textures->GetFeatureSrvGPU(slot).ptr)),
                                 ImVec2(static_cast<float>(previewTexture_->desc.width),
                                        static_cast<float>(previewTexture_->desc.height)));
                } else
                    ImGui::TextDisabled("次の描画でプレビューを作成します。");
            }
        }
    }
    ImGui::End();
#else
    (void)locked;
#endif
}
bool RenderPipeline::DrawCameraSettings(CameraComponent& camera) {
#ifdef USE_IMGUI
    if (!ImGui::CollapsingHeader("描画機能の個別設定###CameraRenderFeatures"))
        return false;
    Json root;
    std::string error;
    if (!VisualScriptJson::JsonParser(camera.GetRenderFeatureOverrides()).Parse(root, error))
        root = Object();
    bool changed = false;
    for (const auto& f : features_) {
        const auto d = f->Describe();
        if (d.id.starts_with("Engine.Core."))
            continue;
        ImGui::PushID(d.id.c_str());
        bool override = root.object.contains(d.id);
        if (ImGui::Checkbox((d.name + "を上書き").c_str(), &override)) {
            if (override) {
                auto value = Default(d);
                const auto effective = Settings(d.id);
                value.object["enabled"] = Boolean(effective.enabled);
                for (const auto& [key, n] : effective.parameters)
                    value.object["parameters"].object[key] = Number(n);
                root.object[d.id] = value;
            } else
                root.object.erase(d.id);
            changed = true;
        }
        if (override) {
            auto& value = root.object[d.id];
            bool enabled = value.Find("enabled") ? value.Find("enabled")->boolean : d.enabled;
            if (ImGui::Checkbox("有効", &enabled)) {
                value.object["enabled"] = Boolean(enabled);
                changed = true;
            }
            changed = DrawParameters(d, value) || changed;
        }
        ImGui::PopID();
    }
    if (changed)
        camera.SetRenderFeatureOverrides(VisualScriptJson::Dump(root));
    return changed;
#else
    (void)camera;
    return false;
#endif
}
void RenderPipeline::BuildPreview(RenderGraph& graph, RenderView& view) {
    const auto& textures = device_.resources.Textures();
    auto selected = textures.find(previewName_);
    if (selected == textures.end() || previewName_.starts_with("DebugPreview"))
        return;
    auto source = selected->second;
    ResourceId sourceId = InvalidResource;
    for (ResourceId i = 0; i < graph.Resources().size(); ++i)
        if (graph.Resources()[i].native.Get() == source->native.Get()) {
            sourceId = i;
            break;
        }
    if (sourceId == InvalidResource) {
        if (source->state == D3D12_RESOURCE_STATE_COMMON)
            return;
        sourceId = view.Import(graph, source, source->state, true);
    }
    const bool array = source->desc.layers > 1;
    auto shader = device_.shaders.Load("Shaders/Features/DebugPreview.CS.hlsl", L"cs_6_0",
                                       array ? L"PreviewArray" : L"Preview2D");
    if (!shader.code)
        return;
    D3D12_DESCRIPTOR_RANGE ranges[2]{{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, array ? 1u : 0u, 0, 0},
                                     {D3D12_DESCRIPTOR_RANGE_TYPE_UAV, 1, 0, 0, 0}};
    D3D12_ROOT_PARAMETER parameters[3]{};
    for (int i = 0; i < 2; ++i) {
        parameters[i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        parameters[i].DescriptorTable = {1, &ranges[i]};
    }
    parameters[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    parameters[2].Constants = {0, 0, 6};
    D3D12_ROOT_SIGNATURE_DESC desc{};
    desc.NumParameters = 3;
    desc.pParameters = parameters;
    const auto suffix = array ? "Array" : "2D";
    auto root = device_.pipelines.RootSignature(std::string("DebugPreview.Root.") + suffix, desc);
    D3D12_COMPUTE_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = root.Get();
    pso.CS = {shader.code->GetBufferPointer(), shader.code->GetBufferSize()};
    auto* pipeline = device_.pipelines.Compute(std::string("DebugPreview.PSO.") + suffix, pso);
    uint32_t sourceWidth = source->desc.width, sourceHeight = source->desc.height;
    if (source->native.Get() == view.color->native.Get() ||
        source->native.Get() == view.depth->native.Get()) {
        sourceWidth = view.width;
        sourceHeight = view.height;
    }
    RenderTextureDesc outputDesc;
    outputDesc.width = 256;
    outputDesc.height =
        (std::clamp)(static_cast<uint32_t>(256ull * sourceHeight / sourceWidth), 1u, 256u);
    outputDesc.format = outputDesc.srv = DXGI_FORMAT_R8G8B8A8_UNORM;
    outputDesc.flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    auto output = device_.resources.Texture("DebugPreview.Output", outputDesc);
    const auto target =
        view.Import(graph, output, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, false);
    struct Constants {
        uint32_t width, height, sourceWidth, sourceHeight, layer, depth;
    } constants{outputDesc.width,
                outputDesc.height,
                sourceWidth,
                sourceHeight,
                (std::min)(previewLayer_, source->desc.layers - 1),
                source->desc.srv == DXGI_FORMAT_R32_FLOAT ||
                        source->desc.srv == DXGI_FORMAT_R24_UNORM_X8_TYPELESS
                    ? 1u
                    : 0u};
    auto* resources = &device_.resources;
    graph.AddPass({"Engine.DebugTexturePreview",
                   Stage::BeforeUI,
                   {{sourceId, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, Access::Read},
                    {target, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, Access::Write}},
                   [source, output, root, pipeline, constants, resources](auto* commands) {
                       resources->Bind(commands);
                       commands->SetComputeRootSignature(root.Get());
                       commands->SetPipelineState(pipeline);
                       commands->SetComputeRootDescriptorTable(0, source->srvGPU);
                       commands->SetComputeRootDescriptorTable(1, output->uavGPU);
                       commands->SetComputeRoot32BitConstants(2, 6, &constants, 0);
                       commands->Dispatch((constants.width + 7) / 8, (constants.height + 7) / 8, 1);
                   },
                   {}});
    previewTexture_ = output;
}

} // namespace Rendering

bool Rendering::RenderPipeline::ReplaceFeature(std::unique_ptr<IRenderFeature> feature,
                                               std::string& error) {
    if (rendering_ || !feature) {
        error = "Cannot replace a render feature while recording.";
        return false;
    }
    const auto id = feature->Describe().id;
    try {
        if (initialized_)
            feature->Initialize(device_);
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
    auto it = std::find_if(features_.begin(), features_.end(),
                           [&](const auto& item) { return item->Describe().id == id; });
    if (it == features_.end())
        features_.push_back(std::move(feature));
    else {
        if (device_.dx)
            device_.dx->WaitForGpu();
        *it = std::move(feature);
    }
    error.clear();
    return true;
}

bool Rendering::RenderPipeline::HasFeature(const std::string& id) const {
    return std::any_of(features_.begin(), features_.end(),
                       [&](const auto& feature) { return feature->Describe().id == id; });
}
