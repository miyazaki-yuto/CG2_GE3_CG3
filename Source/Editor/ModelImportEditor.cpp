#include "ModelImportEditor.h"
#include "AssetCatalog.h"
#include "AssetManager.h"
#include "DirectXCommon.h"
#include "Graphics.h"
#include "Model.h"
#include "ModelRendererComponent.h"
#include "Scene.h"
#include "TextureManager.h"
#include "VisualScriptParameters.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
#include <algorithm>
#include <array>
#include <cstring>
ModelImportEditor::ModelImportEditor() = default;
ModelImportEditor::~ModelImportEditor() {
  if (graphics_)
    graphics_->FlushGpu();
}
#ifdef USE_IMGUI
namespace {
bool Input(const char *label, std::string &text) {
  std::array<char, 2048> buffer{};
  std::copy_n(text.data(), (std::min)(text.size(), buffer.size() - 1),
              buffer.data());
  if (ImGui::InputText(label, buffer.data(), buffer.size())) {
    text = buffer.data();
    return true;
  }
  return false;
}
} // namespace
void ModelImportEditor::Open(AssetManager &assets, const std::string &guid) {
  if (graphics_)
    graphics_->FlushGpu();
  previewScene_.reset();
  previewImage_.reset();
  previewSettings_.clear();
  guid_ = guid;
  path_ = assets.GetAssetPath(guid);
  preview_ = {};
  textures_.clear();
  takes_.clear();
  addSource_.clear();
  error_.clear();
  open_ = true;
  if (!ModelImportService::LoadSettings(path_, settings_, error_))
    return;
  ModelImportService::Textures(path_, settings_, textures_, error_);
  ModelImportService::ListTakes(path_, settings_, takes_[""], error_);
}
bool ModelImportEditor::Draw(AssetManager &assets, bool locked,
                             ModelImportService::Preview &apply) {
  if (!open_)
    return false;
  bool ready = false, changed = false;
  ImGui::SetNextWindowSize(ImVec2(920, 710), ImGuiCond_FirstUseEver);
  if (ImGui::Begin("モデル・アニメーションの取り込み###Model Import", &open_)) {
    ImGui::TextWrapped("%s", path_.c_str());
    ImGui::TextUnformatted(
        "共有モデルの設定です。同じアセットを使うすべての配置へ反映します。");
    ImGui::Text("FBX: %s / ボーン上限128 / 1頂点4ウェイト",
                ModelImportService::FbxAvailable() ? "利用可能"
                                                   : "Assimpの再ビルドが必要");
    ImGui::BeginDisabled(locked);
    changed |= ImGui::Checkbox("単位を自動変換（FBX → メートル）",
                               &settings_.automaticUnits);
    changed |= ImGui::DragFloat("追加の大きさ倍率", &settings_.scale, .01f,
                                .0001f, 10000, "%.4f");
    changed |= ImGui::DragFloat("正面方向の補正（度）", &settings_.yawDegrees,
                                1, -360, 360);
    changed |=
        ImGui::Checkbox("アニメーションを取り込む", &settings_.animations);
    if (ImGui::CollapsingHeader("詳細な変換設定")) {
      changed |= ImGui::Checkbox("FBXの回転支点・補助ノードを保持",
                                 &settings_.preservePivots);
      changed |=
          ImGui::DragFloat("時間単位が不明なときのTicks/秒",
                           &settings_.fallbackTicksPerSecond, 1, 1, 100000);
      ImGui::TextWrapped("この値は書き出しFPSとは別です。通常は元ファイルの時間"
                         "単位を使用します。");
    }
    if (ImGui::CollapsingHeader("画像の対応付け",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      for (const auto &image : textures_) {
        if (image.embedded)
          continue;
        ImGui::PushID(image.key.c_str());
        ImGui::TextWrapped("%s", image.key.c_str());
        const auto it = settings_.textures.find(image.key);
        const auto caption =
            it == settings_.textures.end() ? image.path : it->second;
        if (ImGui::BeginCombo("画像", caption.c_str())) {
          if (ImGui::Selectable("元データの参照へ戻す",
                                it == settings_.textures.end())) {
            settings_.textures.erase(image.key);
            changed = true;
          }
          for (const auto &texture : assets.GetAssets(AssetType::Texture))
            if (ImGui::Selectable(texture.filePath.c_str())) {
              settings_.textures[image.key] = AssetPaths::Text(
                  AssetPaths::From(texture.filePath)
                      .lexically_relative(
                          AssetPaths::From(path_).parent_path()));
              changed = true;
            }
          ImGui::EndCombo();
        }
        ImGui::PopID();
      }
      if (textures_.empty())
        ImGui::TextUnformatted("外部画像の参照はありません。");
    }
    if (ImGui::CollapsingHeader("アニメーション・クリップ",
                                ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::Checkbox("区間をフレーム表示", &frames_);
      ImGui::SameLine();
      changed |= ImGui::DragFloat("表示FPS", &settings_.displayFps, 1, 1, 240);
      ImGui::TextWrapped("区間は開始を含み終了で停止します。終了=-"
                         "1は元クリップの末尾です。移動はCharacterMotorで制御し"
                         "、歩行にはインプレース素材を使用してください。");
      if (settings_.clips.empty()) {
        ImGui::TextUnformatted(
            "現在は元ファイルの全クリップを使用しています。");
        if (ImGui::Button("元クリップを編集可能に展開")) {
          for (const auto &take : takes_[""]) {
            ModelImportClip c;
            c.id = take.id;
            c.name = c.sourceTake = take.name;
            settings_.clips.push_back(std::move(c));
          }
          changed = true;
        }
      }
      for (size_t i = 0; i < settings_.clips.size(); ++i) {
        auto &clip = settings_.clips[i];
        ImGui::PushID(clip.id.c_str());
        changed |= Input("表示名", clip.name);
        ImGui::TextWrapped("元: %s / %s",
                           clip.sourceGuid.empty()
                               ? "このモデル"
                               : assets.GetAssetPath(clip.sourceGuid).c_str(),
                           clip.sourceTake.c_str());
        const float factor = frames_ ? settings_.displayFps : 1;
        float start = clip.start * factor,
              end = clip.end < 0 ? -1 : clip.end * factor;
        if (ImGui::DragFloat(frames_ ? "開始フレーム" : "開始秒", &start,
                             frames_ ? 1 : .01f)) {
          clip.start = start / factor;
          changed = true;
        }
        ImGui::SameLine();
        if (ImGui::DragFloat(frames_ ? "終了フレーム" : "終了秒", &end,
                             frames_ ? 1 : .01f)) {
          clip.end = end < 0 ? -1 : end / factor;
          changed = true;
        }
        changed |= ImGui::Checkbox("既定でループ", &clip.loop);
        ImGui::SameLine();
        if (ImGui::Button("削除")) {
          settings_.clips.erase(settings_.clips.begin() +
                                static_cast<ptrdiff_t>(i));
          changed = true;
          ImGui::PopID();
          break;
        }
        if (ImGui::BeginCombo("元クリップ", clip.sourceTake.c_str())) {
          if (!takes_.contains(clip.sourceGuid))
            ModelImportService::ListTakes(assets.GetAssetPath(clip.sourceGuid),
                                          settings_, takes_[clip.sourceGuid],
                                          error_);
          for (const auto &take : takes_[clip.sourceGuid])
            if (ImGui::Selectable(take.name.c_str(),
                                  take.name == clip.sourceTake)) {
              clip.sourceTake = take.name;
              changed = true;
            }
          ImGui::EndCombo();
        }
        ImGui::Separator();
        ImGui::PopID();
      }
      const auto sourceCaption = addSource_.empty()
                                     ? std::string("このモデル")
                                     : assets.GetAssetPath(addSource_);
      if (ImGui::BeginCombo("追加する動きのモデル", sourceCaption.c_str())) {
        if (ImGui::Selectable("このモデル", addSource_.empty()))
          addSource_.clear();
        for (const auto &asset : assets.GetAssets(AssetType::Model))
          if (asset.guid != guid_ &&
              ImGui::Selectable(asset.filePath.c_str(),
                                addSource_ == asset.guid))
            addSource_ = asset.guid;
        ImGui::EndCombo();
      }
      if (ImGui::Button("元クリップ一覧を更新")) {
        ModelImportService::ListTakes(
            addSource_.empty() ? path_ : assets.GetAssetPath(addSource_),
            settings_, takes_[addSource_], error_);
      }
      if (auto found = takes_.find(addSource_); found != takes_.end())
        for (const auto &take : found->second) {
          ImGui::PushID(take.name.c_str());
          if (ImGui::Button((take.name + " を追加").c_str())) {
            ModelImportClip c;
            c.id = VisualScriptParameters::NewId();
            c.name = c.sourceTake = take.name;
            c.sourceGuid = addSource_;
            settings_.clips.push_back(std::move(c));
            changed = true;
          }
          ImGui::SameLine();
          ImGui::Text("%.2f秒", take.seconds);
          ImGui::PopID();
        }
    }
    if (changed)
      preview_.valid = false;
    if (ImGui::Button("変更・取り込み結果を確認"))
      ModelImportService::PreviewEdit(assets, guid_, settings_, preview_,
                                      error_);
    ImGui::SameLine();
    ImGui::BeginDisabled(!preview_.valid);
    if (ImGui::Button("共有設定を保存して再取り込み")) {
      apply = preview_;
      ready = true;
      preview_.valid = false;
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("保存済み設定へ戻す"))
      Open(assets, guid_);
    ImGui::EndDisabled();
    DrawPreview(assets, locked);
    if (locked)
      ImGui::TextUnformatted(
          "再生・デバッグ停止中は取り込み設定を変更できません。");
    if (!error_.empty())
      ImGui::TextWrapped("%s", error_.c_str());
    if (preview_.valid) {
      const auto &report = preview_.report;
      ImGui::Separator();
      ImGui::Text("頂点:%u / メッシュ:%u / ボーン:%u", report.vertices,
                  report.meshes, report.bones);
      for (const auto &change : preview_.changes)
        ImGui::TextWrapped("%s", change.c_str());
      for (const auto &warning : report.warnings)
        ImGui::TextWrapped("注意: %s", warning.c_str());
      for (const auto &clip : report.clips)
        ImGui::Text("%s: %.3f秒", clip.name.c_str(), clip.seconds);
    }
  }
  ImGui::End();
  return ready;
}

void ModelImportEditor::DrawPreview(AssetManager &assets, bool locked) {
  auto *graphics = assets.GetGraphics();
  if (!graphics || !graphics->GetTextureManager())
    return;
  graphics_ = graphics;
  ImGui::SeparatorText("保存前のアニメーションプレビュー");
  ImGui::BeginDisabled(locked);
  if (ImGui::Button("現在の設定でプレビューを更新")) {
    ModelImportReport report;
    if (ModelImportService::Inspect(path_, settings_, report, error_)) {
      auto model = graphics->CreateModel(path_, &settings_);
      if (!model)
        error_ = "プレビュー用モデルを作成できません。最後に成功した表示を維持"
                 "します。";
      else {
        graphics->FlushGpu();
        auto scene = std::make_unique<Scene>("Model import preview");
        const int white = graphics->LoadTexture("Resources/White.png");
        auto *renderer =
            scene->CreateGameObject("Preview")
                .AddComponent<ModelRendererComponent>(
                    std::shared_ptr<Model>(std::move(model)), white);
        renderer->SetLightingEnabled(false);
        renderer->SetFrustumCullingEnabled(false);
        const auto *imported = renderer->GetModel();
        if (imported->HasBounds()) {
          const auto low = imported->GetBoundsMin(),
                     high = imported->GetBoundsMax();
          const float extent = (std::max)({high.x - low.x, high.y - low.y,
                                           high.z - low.z, .001f});
          auto &transform =
              renderer->GetOwner()->GetTransform().GetLocalTransform();
          const float scale = 2 / extent;
          transform.scale = {scale, scale, scale};
          transform.translate = {-(low.x + high.x) * .5f * scale,
                                 -(low.y + high.y) * .5f * scale,
                                 -(low.z + high.z) * .5f * scale};
          ImGui::Text("元の高さ: %.3f m", high.y - low.y);
        }
        previewScene_ = std::move(scene);
        previewSettings_ = settings_.ToJson();
        previewPlaying_ = false;
        previewClip_.clear();
      }
    }
  }
  if (previewScene_) {
    auto *renderer = previewScene_->FindGameObject("Preview")
                         ->GetComponent<ModelRendererComponent>();
    const auto *model = renderer->GetModel();
    if (previewSettings_ != settings_.ToJson())
      ImGui::TextUnformatted("最後に成功した設定のプレビューです。更新すると編"
                             "集内容を確認できます。");
    if (model->GetAnimationCount()) {
      const int selected = model->FindAnimationIndex(previewClip_);
      const auto *current =
          selected >= 0 ? model->GetAnimation(static_cast<uint32_t>(selected))
                        : model->GetAnimation(0);
      if (ImGui::BeginCombo("再生クリップ", current->name.c_str())) {
        for (uint32_t i = 0; i < model->GetAnimationCount(); ++i) {
          const auto *clip = model->GetAnimation(i);
          if (ImGui::Selectable(clip->name.c_str(), clip == current)) {
            previewClip_ = clip->id;
            AnimationPlayOptions options;
            options.loop = clip->defaultLoop;
            options.restart = true;
            options.blendSeconds = .15f;
            renderer->CrossFade(previewClip_, options, error_);
          }
        }
        ImGui::EndCombo();
      }
      if (ImGui::Button(previewPlaying_ ? "一時停止" : "再生"))
        previewPlaying_ = !previewPlaying_;
      ImGui::SameLine();
      if (ImGui::Button("先頭へ")) {
        renderer->SetAnimationTime(0);
        previewPlaying_ = false;
      }
      float time = renderer->GetAnimationTime();
      if (ImGui::SliderFloat(
              "再生位置（秒）", &time, 0,
              (std::max)(.0001f, renderer->GetCurrentAnimationDuration()))) {
        renderer->SetAnimationTime(time);
        previewPlaying_ = false;
      }
      if (previewPlaying_ && !locked)
        renderer->PreviewAnimation(ImGui::GetIO().DeltaTime);
    }
    if (!locked) {
      auto image = graphics->RenderMaterialPreview(
          *previewScene_, 0, yaw_, pitch_, distance_, {.035f, .035f, .04f, 1},
          .6f, 1, false, {}, {}, error_, 384);
      if (image)
        previewImage_ = std::move(image);
    }
    if (previewImage_) {
      auto *textures = graphics->GetTextureManager();
      const auto slot = textures->ReserveFeatureSrv();
      graphics->Renderer().Device().dx->GetDevice()->CopyDescriptorsSimple(
          1, textures->GetFeatureSrvCPU(slot), previewImage_->srvCPU,
          D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
      ImGui::Image(static_cast<ImTextureID>(static_cast<uintptr_t>(
                       textures->GetFeatureSrvGPU(slot).ptr)),
                   ImVec2(300, 300));
      if (ImGui::IsItemHovered() && !locked) {
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
          yaw_ += ImGui::GetIO().MouseDelta.x * .01f;
          pitch_ = std::clamp(pitch_ + ImGui::GetIO().MouseDelta.y * .01f,
                              -1.4f, 1.4f);
        }
        distance_ = std::clamp(distance_ - ImGui::GetIO().MouseWheel * .25f,
                               1.2f, 12.f);
      }
    }
  }
  ImGui::EndDisabled();
  ImGui::TextUnformatted("ここではアニメーションの姿勢だけを更新します。ゲーム"
                         "のStart/Updateや終了イベントは実行しません。");
}

#else
void ModelImportEditor::Open(AssetManager &, const std::string &) {}
bool ModelImportEditor::Draw(AssetManager &, bool,
                             ModelImportService::Preview &) {
  return false;
}
#endif
