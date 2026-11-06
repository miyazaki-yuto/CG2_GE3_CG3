#include "ShaderGraphPreview.h"
#include "ShaderGraphEditor.h"
#include "ShaderGraphCompiler.h"
#include "Graphics.h"
#include "DirectXCommon.h"
#include "Model.h"
#include "Material.h"
#include "Scene.h"
#include "ModelRendererComponent.h"
#include "TextureManager.h"
#include "VisualScriptAuthoring.h"
#include "Source/Rendering/ShaderGraphPostFeature.h"
#include <sstream>
#include <cmath>
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace {
std::string Text(const std::filesystem::path& p) {
    auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
} // namespace
ShaderGraphEditor::ShaderGraphEditor() = default;
ShaderGraphEditor::~ShaderGraphEditor() = default;
ShaderGraphPreview::ShaderGraphPreview() = default;
ShaderGraphPreview::~ShaderGraphPreview() = default;
void ShaderGraphEditor::SetPreviewModel(std::shared_ptr<Model> model) {
    previewModel_ = std::move(model);
}
void ShaderGraphEditor::DrawPreview() {
    if (!graphics_)
        return;
    if (!preview_)
        preview_ = std::make_unique<ShaderGraphPreview>();
    preview_->Draw(*this);
}
void ShaderGraphPreview::Meshes(Graphics& graphics) {
    if (!models_.empty())
        return;
    const auto directory = std::filesystem::absolute(".local/ShaderGraphPreview/Meshes");
    std::string error;
    std::vector<std::string> objects;
    std::ostringstream sphere;
    constexpr int longitude = 24, latitude = 16;
    for (int y = 0; y <= latitude; ++y)
        for (int x = 0; x <= longitude; ++x) {
            const float u = static_cast<float>(x) / longitude, v = static_cast<float>(y) / latitude;
            const float theta = u * 6.2831853f, phi = v * 3.14159265f;
            const float px = std::sin(phi) * std::cos(theta), py = std::cos(phi),
                        pz = std::sin(phi) * std::sin(theta);
            sphere << "v " << px << ' ' << py << ' ' << pz << "\nvt " << u << ' ' << v << "\nvn "
                   << px << ' ' << py << ' ' << pz << '\n';
        }
    const auto face = [&](std::ostringstream& out, int a, int b, int c) {
        out << "f " << a << '/' << a << '/' << a << ' ' << b << '/' << b << '/' << b << ' ' << c
            << '/' << c << '/' << c << '\n';
    };
    for (int y = 0; y < latitude; ++y)
        for (int x = 0; x < longitude; ++x) {
            const int a = y * (longitude + 1) + x + 1, b = a + longitude + 1;
            face(sphere, a, a + 1, b);
            face(sphere, a + 1, b + 1, b);
        }
    objects.push_back(sphere.str());
    objects.push_back(
        "v -1 -1 0\nv 1 -1 0\nv 1 1 0\nv -1 1 0\nvt 0 1\nvt 1 1\nvt 1 0\nvt 0 0\nvn 0 0 -1\nf 1/1/1 3/3/1 2/2/1\nf 1/1/1 4/4/1 3/3/1\n");
    objects.push_back(
        "v -0.8 -0.8 -0.8\nv 0.8 -0.8 -0.8\nv 0.8 0.8 -0.8\nv -0.8 0.8 -0.8\nv -0.8 -0.8 0.8\nv 0.8 -0.8 0.8\nv 0.8 0.8 0.8\nv -0.8 0.8 0.8\nf 1 3 2\nf 1 4 3\nf 5 6 7\nf 5 7 8\nf 1 2 6\nf 1 6 5\nf 4 8 7\nf 4 7 3\nf 1 5 8\nf 1 8 4\nf 2 3 7\nf 2 7 6\n");
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto path = directory / (std::to_string(i) + ".obj");
        if (!VisualScriptAuthoring::WriteText(Text(path), objects[i], error))
            throw std::runtime_error(error);
        auto model = graphics.CreateModel(Text(path));
        if (!model)
            throw std::runtime_error("Preview mesh unavailable");
        models_.push_back(std::shared_ptr<Model>(std::move(model)));
    }
    scene_ = std::make_unique<Scene>("Material Preview");
    scene_->SetRuntimeUpdateEnabled(false);
}
bool ShaderGraphPreview::Prepare(ShaderGraphEditor& editor) {
    const auto directory = std::filesystem::absolute(
        std::filesystem::path(".local/ShaderGraphPreview") / Path(editor.graphId_));
    const std::string name = editor.graphName_.data();
    std::vector<ShaderGraphEditor::Diagnostic> errors;
    auto visualization = ShaderGraphCompiler::Visualize(
        editor, editor.previewChannel_, editor.previewNode_, editor.previewPin_, errors);
    if (!visualization) {
        editor.diagnostics_ = errors;
        error_ = errors.empty() ? "プレビューを作成できません。" : errors.front().message;
        return false;
    }
    auto& document = *visualization;
    using S = ShaderGraphCompiler::Stage;
    std::map<std::filesystem::path, std::string> files;
    const bool post = editor.settings_.domain == ShaderGraphEditor::Domain::PostProcess;
    if (post)
        files[directory / Path(name + ".generated.CS.hlsl")] =
            ShaderGraphCompiler::Generate(document, S::Compute, errors);
    else {
        files[directory / Path(name + ".generated.VS.hlsl")] =
            ShaderGraphCompiler::Generate(document, S::Vertex, errors);
        files[directory / Path(name + ".generated.PS.hlsl")] =
            ShaderGraphCompiler::Generate(document, S::Pixel, errors);
        files[directory / Path(name + ".generated.Shadow.PS.hlsl")] =
            ShaderGraphCompiler::Generate(document, S::ShadowPixel, errors);
    }
    if (!errors.empty()) {
        editor.diagnostics_ = errors;
        error_ = errors.front().message;
        return false;
    }
    VisualScriptJson::JsonValue json;
    std::string error;
    if (!VisualScriptJson::JsonParser(document.ShaderDefinition(directory)).Parse(json, error)) {
        error_ = error;
        return false;
    }
    const auto identity = "Preview." + editor.graphId_;
    json.object["name"].string = identity;
    json.object["featureId"].string = identity;
    json.object["preview"].type = VisualScriptJson::JsonValue::Type::Boolean;
    json.object["preview"].boolean = true;
    const auto definition = directory / Path(name + (post ? ".post.json" : ".shader.json"));
    files[definition] = VisualScriptJson::Dump(json, true);
    for (const auto& [path, text] : files)
        if (!VisualScriptAuthoring::WriteText(Text(path), text, error)) {
            error_ = error;
            return false;
        }
    std::ostringstream log;
    const bool ok =
        post ? Rendering::InstallShaderGraphPostFeature(graphics_->Renderer(), definition, error)
             : graphics_->GetShaderManager()->LoadShaderDefinition(definition, log, true);
    if (!ok) {
        error_ = post ? error : log.str() + graphics_->GetShaderManager()->GetLastError();
        return false;
    }
    if (post) {
        postId_ = "Graph.Post." + identity;
        live_.reset();
    } else {
        postId_.clear();
        live_ = graphics_->CreateMaterial(identity);
    }
    error_.clear();
    return true;
}
void ShaderGraphPreview::Draw(ShaderGraphEditor& editor) {
#ifdef USE_IMGUI
    if (!ImGui::CollapsingHeader("マテリアルプレビュー", ImGuiTreeNodeFlags_DefaultOpen))
        return;
    graphics_ = editor.graphics_;
    const double now = ImGui::GetTime();
    if (lastTime_ > 0 && playing_)
        time_ += static_cast<float>(now - lastTime_) * speed_;
    lastTime_ = now;
    const bool controls = editor.mode_ != ShaderGraphEditor::EditMode::Simple ||
                          ImGui::CollapsingHeader("視点・ライト・時間の設定");
    if (controls) {
        ImGui::Checkbox("再生", &playing_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(80);
        ImGui::DragFloat("速度", &speed_, .05f, 0, 4, "%.2f", ImGuiSliderFlags_AlwaysClamp);
        ImGui::SetNextItemWidth(130);
        ImGui::DragFloat("時刻（秒）", &time_, .02f, 0, 36000, "%.2f",
                         ImGuiSliderFlags_AlwaysClamp);
        const char* shapes[]{"球", "平面", "立方体", "選択したモデル"};
        ImGui::Combo("形状", &shape_, shapes, 4);
    }
    int channel = static_cast<int>(editor.previewChannel_);
    const char* channels[]{"最終結果", "ベースカラー", "法線",      "粗さ",
                           "金属度",   "透明度",       "選択ノード"};
    if ((!editor.previewMaterial_ && editor.previewPostFeature_.empty()) &&
        ImGui::BeginCombo("表示内容", channels[channel])) {
        for (int i = 0; i < 7; ++i) {
            ImGui::BeginDisabled(editor.settings_.domain ==
                                     ShaderGraphEditor::Domain::PostProcess &&
                                 i >= 2 && i <= 4);
            if (ImGui::Selectable(channels[i], channel == i)) {
                const int selected = editor.selection_.size() == 1 ? *editor.selection_.begin()
                                                                   : editor.previewNode_;
                editor.SetPreviewChannel(static_cast<ShaderGraphEditor::PreviewChannel>(i),
                                         selected);
            }
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    if (editor.previewChannel_ == ShaderGraphEditor::PreviewChannel::Node) {
        if (editor.selection_.size() == 1 && *editor.selection_.begin() != editor.previewNode_) {
            editor.previewNode_ = *editor.selection_.begin();
            editor.previewPin_ = "Value";
        }
        if (const auto* node = editor.FindNode(editor.previewNode_)) {
            const auto pins = editor.OutputPins(*node);
            if (!pins.empty() && std::none_of(pins.begin(), pins.end(), [&](const auto& p) {
                    return p.name == editor.previewPin_;
                }))
                editor.previewPin_ = pins.front().name;
            if (ImGui::BeginCombo("出力", editor.previewPin_.c_str())) {
                for (const auto& p : pins)
                    if (ImGui::Selectable(p.label.c_str(), p.name == editor.previewPin_))
                        editor.previewPin_ = p.name;
                ImGui::EndCombo();
            }
        }
    }
    const bool post = editor.settings_.domain == ShaderGraphEditor::Domain::PostProcess;
    const auto appliedPost = "Graph.Post." + editor.graphId_;
    const bool applied = post ? graphics_->Renderer().HasFeature(appliedPost)
                              : graphics_->GetShaderManager()->GetMaterialPipelineState(
                                    editor.graphName_.data()) != nullptr;
    ImGui::BeginDisabled(editor.previewMaterial_ || !applied ||
                         editor.previewChannel_ != ShaderGraphEditor::PreviewChannel::Final);
    ImGui::Checkbox("最後の適用状態を表示", &compare_);
    ImGui::EndDisabled();
    if (editor.previewMaterial_ || !applied ||
        editor.previewChannel_ != ShaderGraphEditor::PreviewChannel::Final)
        compare_ = false;
    if (controls) {
        ImGui::ColorEdit3("背景", background_);
        ImGui::SliderFloat("ライト方向", &lightYaw_, -3.14159f, 3.14159f);
        ImGui::SliderFloat("強度", &intensity_, 0, 5);
        ImGui::Checkbox("環境光", &environment_);
    }
    if (editor.previewMaterial_) {
        live_ = editor.previewMaterial_;
        postId_.clear();
        deadline_ = 0;
    }
    if ((!editor.previewMaterial_ && editor.previewPostFeature_.empty()) &&
        now >= dependencyCheck_) {
        dependencyCheck_ = now + .5;
        dependencyRevision_ = editor.ExternalRevision();
    }
    const auto revision = editor.Serialize() + dependencyRevision_ +
                          std::to_string(static_cast<int>(editor.previewChannel_)) + ":" +
                          std::to_string(editor.previewNode_) + ":" + editor.previewPin_;
    if ((!editor.previewMaterial_ && editor.previewPostFeature_.empty()) && revision != observed_) {
        observed_ = revision;
        deadline_ = now + .3;
    }
    if (!editor.previewPostFeature_.empty()) {
        postId_ = editor.previewPostFeature_;
        live_.reset();
        deadline_ = 0;
        compare_ = false;
    }
    if (deadline_ > 0 && now >= deadline_) {
        deadline_ = 0;
        Prepare(editor);
    }
    if ((!editor.previewMaterial_ && editor.previewPostFeature_.empty()) &&
        ImGui::Button("プレビューを更新"))
        Prepare(editor);
    try {
        Meshes(*graphics_);
        std::shared_ptr<Model> model = shape_ == 3
                                           ? editor.previewModel_
                                           : models_[static_cast<size_t>(std::clamp(shape_, 0, 2))];
        if (!model) {
            model = models_[0];
            if (shape_ == 3)
                ImGui::TextDisabled("モデルが未選択のため球を表示します。");
        }
        auto* object = scene_->FindGameObject("Preview");
        if (!object)
            object = &scene_->CreateGameObject("Preview");
        auto* renderer = object->GetComponent<ModelRendererComponent>();
        const int white = graphics_->LoadTexture("Resources/white.png");
        if (!renderer)
            renderer = object->AddComponent<ModelRendererComponent>(model, white);
        else if (renderer->GetSharedModel() != model)
            renderer->SetModel(model);
        auto& transform = object->GetTransform().GetLocalTransform();
        transform.translate = {0, 0, 0};
        transform.scale = {1, 1, 1};
        if (shape_ == 3 && editor.previewModel_) {
            const auto min = model->GetBoundsMin(), max = model->GetBoundsMax();
            const float extent = (std::max)({max.x - min.x, max.y - min.y, max.z - min.z, .001f});
            const float scale = 2 / extent;
            transform.scale = {scale, scale, scale};
            transform.translate = {-(min.x + max.x) * .5f * scale, -(min.y + max.y) * .5f * scale,
                                   -(min.z + max.z) * .5f * scale};
        }
        auto material = compare_ ? graphics_->CreateMaterial(editor.graphName_.data()) : live_;
        for (uint32_t i = 0; i < model->GetMaterialCount(); ++i) {
            if (material)
                renderer->SetShaderMaterial(i, material);
            else
                renderer->ClearShaderMaterial(i);
        }
        renderer->SetFrustumCullingEnabled(false);
        if (live_ || !postId_.empty() || compare_) {
            std::string error;
            auto image = graphics_->RenderMaterialPreview(
                *scene_, time_, yaw_, pitch_, distance_,
                {background_[0], background_[1], background_[2], 1}, lightYaw_, intensity_,
                environment_, editor.graphId_, compare_ ? (post ? appliedPost : "") : postId_,
                error, editor.mode_ == ShaderGraphEditor::EditMode::Simple ? 512u : 320u);
            if (image)
                image_ = image;
            else if (!error.empty())
                error_ = error;
        }
        if (image_) {
            auto* textures = graphics_->GetTextureManager();
            const auto slot = textures->ReserveFeatureSrv();
            graphics_->Renderer().Device().dx->GetDevice()->CopyDescriptorsSimple(
                1, textures->GetFeatureSrvCPU(slot), image_->srvCPU,
                D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
            const bool simple = editor.mode_ == ShaderGraphEditor::EditMode::Simple;
            const auto available = ImGui::GetContentRegionAvail();
            const float size = (std::min)({simple ? 512.f : 320.f, available.x,
                                           simple ? (std::max)(160.f, available.y - 20) : 320.f});
            ImGui::Image(static_cast<ImTextureID>(
                             static_cast<uintptr_t>(textures->GetFeatureSrvGPU(slot).ptr)),
                         ImVec2(size, size));
            if (ImGui::IsItemHovered()) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    yaw_ += ImGui::GetIO().MouseDelta.x * .01f;
                    pitch_ = std::clamp(pitch_ + ImGui::GetIO().MouseDelta.y * .01f, -1.4f, 1.4f);
                }
                distance_ =
                    std::clamp(distance_ * std::pow(.9f, ImGui::GetIO().MouseWheel), 1.f, 100.f);
            }
        }
    } catch (const std::exception& e) {
        error_ = e.what();
    }
    if (!error_.empty())
        ImGui::TextWrapped("プレビュー: %s", error_.c_str());
#else
    (void)editor;
#endif
}
