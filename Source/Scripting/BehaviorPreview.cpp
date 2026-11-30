#include "BehaviorPreview.h"
#include "AssetManager.h"
#include "BehaviorModel.h"
#include "CameraComponent.h"
#include "DirectXCommon.h"
#include "GameObject.h"
#include "Graphics.h"
#include "Material.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "ParticleEmitterComponent.h"
#include "PrimitiveRendererComponent.h"
#include "Scene.h"
#include "Source/Rendering/PostEffectPlayer.h"
#include "TextureManager.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptRuntime.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
#include <algorithm>
#include <atomic>
namespace {
std::atomic<uint64_t> nextPreview{1};
class PreviewFeature final : public Rendering::IRenderFeature {
  public:
    Scene *scene = nullptr;
    const CameraComponent *camera = nullptr;
    std::string id;
    Rendering::FeatureDescription Describe() const override {
        return {id, "目的別処理のプレビュー", false, {}};
    }
    bool EditorPreviewOnly() const override { return true; }
    bool IsScreenEffect() const override { return true; }
    void Build(Rendering::RenderDevice &, Rendering::RenderGraph &graph,
               Rendering::RenderView &view, const Rendering::FeatureSettings &) override {
        const auto kind = view.kind;
        const auto *old = view.camera;
        view.kind = Rendering::RenderView::Kind::Game;
        view.camera = camera;
        scene->PostEffects().Build(graph, view);
        view.kind = kind;
        view.camera = old;
    }
};
} // namespace
BehaviorPreview::BehaviorPreview() = default;
BehaviorPreview::~BehaviorPreview() { Stop(); }
void BehaviorPreview::Stop() {
    if (runtime_) {
        runtime_->StopBehaviors();
        runtime_->CleanupOwnedResources(0);
        runtime_.reset();
    }
    if (graphics_ && !feature_.empty()) {
        std::string ignored;
        graphics_->Renderer().RemoveFeature(feature_, ignored);
    }
    feature_.clear();
    image_.reset();
    subject_ = nullptr;
    scene_.reset();
    playing_ = open_ = false;
}
bool BehaviorPreview::Open(VisualScriptComponent &component, const VisualScriptGraph &document,
                           const VisualScriptNode &node, std::string &error) {
    Stop();
    auto *assets = component.GetAssetManager();
    graphics_ = assets ? assets->GetGraphics() : nullptr;
    if (!graphics_) {
        error = "プレビューに描画環境が必要です。";
        return false;
    }
    BehaviorDefinition definition;
    if (!Behaviors::Resolve(document, node, assets, definition, error))
        return false;
    scene_ = std::make_unique<Scene>("Behavior Preview");
    scene_->SetAssetManager(assets);
    auto *source = component.GetOwner();
    scene_->SetMediaServices(source && source->GetScene() ? source->GetScene()->GetAudioManager()
                                                          : nullptr,
                             graphics_->GetShaderManager());
    subject_ = &scene_->CreateGameObject("プレビュー対象");
    const int white = graphics_->LoadTexture("Resources/White.png");
    if (const auto *original = source ? source->GetComponent<ModelRendererComponent>() : nullptr;
        original && original->GetSharedModel()) {
        auto *renderer = subject_->AddComponent<ModelRendererComponent>(
            original->GetSharedModel(), original->GetFallbackTextureHandle());
        renderer->SetColor(original->GetColor());
        renderer->SetFrustumCullingEnabled(false);
        const auto *model = original->GetModel();
        for (uint32_t i = 0; i < model->GetMaterialCount(); ++i) {
            if (auto material = original->GetShaderMaterial(i))
                renderer->SetShaderMaterial(i, material->RuntimeCopy());
            renderer->SetMaterialTextureAsset(i, original->GetMaterialTextureHandle(i),
                                              original->GetMaterialTextureGuid(i));
        }
        const auto min = model->GetBoundsMin(), max = model->GetBoundsMax();
        const float scale = 2 / (std::max)({max.x - min.x, max.y - min.y, max.z - min.z, .001f});
        subject_->GetTransform().SetScale({scale, scale, scale});
        subject_->GetTransform().SetPosition({-(min.x + max.x) * .5f * scale,
                                              -(min.y + max.y) * .5f * scale,
                                              -(min.z + max.z) * .5f * scale});
    } else
        subject_->AddComponent<PrimitiveRendererComponent>(
            graphics_->GetPrimitiveDrawer(), PrimitiveRendererComponent::PrimitiveType::Sphere,
            white);
    subject_->AddComponent<ParticleEmitterComponent>(graphics_->GetParticleDrawer(), white);
    auto *camera = scene_->CreateGameObject("プレビューカメラ")
                       .AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
    graph_.Clear();
    graph_.GetBehaviors() = document.GetBehaviors();
    if (!graph_.FindBehavior(definition.id))
        graph_.GetBehaviors().push_back(definition);
    graph_.GetFunctions() = document.GetFunctions();
    for (const auto &function : definition.sourceFunctions)
        if (!graph_.FindFunction(function.id))
            graph_.GetFunctions().push_back(function);
    call_ = graph_.AddBehaviorCall(definition, 400, 80).id;
    auto *call = graph_.FindNode(call_);
    call->behaviorOverrides = node.behaviorOverrides;
    call->behaviorCondition = 0;
    call->boolValue = true;
    for (const auto &p : definition.parameters)
        if (p.kind == BehaviorParameter::Kind::GameObject)
            call->behaviorOverrides[p.id] = VisualScriptJson::Number(static_cast<double>(
                p.role == "camera" ? camera->GetOwner()->GetId() : subject_->GetId()));
    const int begin = graph_.AddNode(VisualScriptNodeType::EventStart).id;
    graph_.Connect(begin, 0, call_, 0);
    const int update = graph_.AddNode(VisualScriptNodeType::EventUpdate).id;
    if (definition.whileCondition) { // Execution inputs have one source: the preview begins on its
                                     // first update.
        graph_.DisconnectInput(call_, 0);
        graph_.Connect(update, 0, call_, 0);
    }
    if (!Behaviors::PrepareRuntime(graph_, assets, error)) {
        Stop();
        return false;
    }
    runtime_ = std::make_unique<VisualScriptRuntime>();
    runtime_->ResetVariables(graph_);
    runtime_->SetPreviewMode(true);
    if (!runtime_->ExecuteEvent(graph_, VisualScriptNodeType::EventStart, *subject_, nullptr, 0,
                                error) ||
        !runtime_->UpdateBehaviors(graph_, *subject_, nullptr, 0, error)) {
        Stop();
        return false;
    }
    auto feature = std::make_unique<PreviewFeature>();
    feature_ = "Post.BehaviorPreview." + std::to_string(nextPreview.fetch_add(1));
    feature->id = feature_;
    feature->scene = scene_.get();
    feature->camera = camera;
    if (!graphics_->Renderer().RegisterFeature(std::move(feature), &error)) {
        Stop();
        return false;
    }
    while_ = definition.whileCondition;
    name_ = definition.name;
    time_ = 0;
    condition_ = playing_ = open_ = true;
    error_.clear();
    return true;
}
void BehaviorPreview::Draw() {
#ifdef USE_IMGUI
    if (!open_ || !graphics_ || !runtime_ || !scene_)
        return;
    ImGui::SetNextWindowSize({600, 690}, ImGuiCond_FirstUseEver);
    if (ImGui::Begin("目的別処理の確認###BehaviorPreview", &open_)) {
        ImGui::TextUnformatted(name_.c_str());
        ImGui::TextDisabled("独立した対象で確認しています。ゲームのStart・Updateは実行しません。");
        if (ImGui::Button(playing_ ? "一時停止" : "再開"))
            playing_ = !playing_;
        ImGui::SameLine();
        const bool step = ImGui::Button("1フレーム進める");
        if (while_) {
            ImGui::SameLine();
            ImGui::Checkbox("条件を満たす", &condition_);
        }
        const float dt = step ? 1.f / 60 : playing_ ? (std::min)(ImGui::GetIO().DeltaTime, .1f) : 0;
        if (dt > 0) {
            time_ += dt;
            scene_->PostEffects().Tick(dt);
            graph_.FindNode(call_)->boolValue = condition_;
            if (while_)
                runtime_->ExecuteEvent(graph_, VisualScriptNodeType::EventUpdate, *subject_,
                                       nullptr, dt, error_);
            if (error_.empty())
                runtime_->UpdateBehaviors(graph_, *subject_, nullptr, dt, error_);
            if (auto *renderer = subject_->GetComponent<ModelRendererComponent>()) {
                renderer->TickMaterialTweens(dt);
                renderer->PreviewAnimation(dt);
            }
            if (auto *emitter = subject_->GetComponent<ParticleEmitterComponent>())
                emitter->Update(dt);
            if (!error_.empty())
                playing_ = false;
        }
        auto image = graphics_->RenderMaterialPreview(*scene_, time_, yaw_, pitch_, distance_,
                                                      {.045f, .05f, .06f, 1}, 1, 2, false, feature_,
                                                      feature_, error_, 400);
        if (image)
            image_ = image;
        if (image_) {
            auto *textures = graphics_->GetTextureManager();
            auto slot = textures->ReserveFeatureSrv();
            graphics_->Renderer().Device().dx->GetDevice()->CopyDescriptorsSimple(
                1, textures->GetFeatureSrvCPU(slot), image_->srvCPU,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const float size = (std::min)(400.f, ImGui::GetContentRegionAvail().x);
            ImGui::Image(static_cast<ImTextureID>(
                             static_cast<uintptr_t>(textures->GetFeatureSrvGPU(slot).ptr)),
                         {size, size});
            if (ImGui::IsItemHovered()) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    yaw_ += ImGui::GetIO().MouseDelta.x * .01f;
                    pitch_ = std::clamp(pitch_ + ImGui::GetIO().MouseDelta.y * .01f, -1.4f, 1.4f);
                }
                distance_ =
                    std::clamp(distance_ * (1 - ImGui::GetIO().MouseWheel * .1f), 1.f, 20.f);
            }
        }
        if (const auto it = runtime_->GetBehaviorStatus().find(call_);
            it != runtime_->GetBehaviorStatus().end()) {
            ImGui::Text("%s %.2f秒", it->second.state.c_str(), it->second.elapsed);
            ImGui::TextWrapped("%s", it->second.reason.c_str());
        }
        if (!error_.empty())
            ImGui::TextWrapped("%s", error_.c_str());
        if (ImGui::Button("確認を終了"))
            open_ = false;
    }
    ImGui::End();
    if (!open_)
        Stop();
#endif
}
