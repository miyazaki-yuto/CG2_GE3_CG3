#include "AnimationPlayer.h"
#include "AssetFileOperations.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "Model.h"
#include "ModelImport.h"
#include "ModelImportEditor.h"
#include "TeamWorkspace.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptJson.h"
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_internal.h"
#include <cmath>
#include <crtdbg.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace VisualScriptJson;
void Check(bool b, const std::string &e) {
  if (!b)
    throw std::runtime_error(e);
}
std::string Read(const std::string &p) {
  std::string s, e;
  Check(VisualScriptAuthoring::ReadText(p, s, e), e);
  return s;
}
void Write(const std::string &p, const std::string &s) {
  std::string e;
  Check(VisualScriptAuthoring::WriteText(p, s, e), e);
}
bool Near(const Matrix4x4 &a, const Matrix4x4 &b) {
  for (int i = 0; i < 4; ++i)
    for (int j = 0; j < 4; ++j)
      if (std::abs(a.m[i][j] - b.m[i][j]) > .0003f)
        return false;
  return true;
}
struct Loaded {
  Model model;
  std::vector<TextureVertexData> vertices;
  std::vector<uint32_t> indices;
};
bool Load(const std::string &p, Loaded &data,
          const ModelImportSettings *s = nullptr) {
  std::string image;
  return data.model.LoadModelFile(p, data.vertices, data.indices, image, s);
}
float Height(const Loaded &data) {
  float min = 1e20f, max = -1e20f;
  for (const auto &mesh : data.model.GetSubMeshes())
    for (auto index : data.indices) {
      const auto &v = data.vertices[index].position;
      auto p = Transform({v.x, v.y, v.z}, mesh.nodeTransform);
      min = (std::min)(min, p.y);
      max = (std::max)(max, p.y);
    }
  return max - min;
}
int main() {
  std::cout.setf(std::ios::unitbuf);
  _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
  _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
  try {
    Check(ModelImportService::FbxAvailable(), "FBX importer is absent");
    AssetType type;
    Check(AssetManager::DetectType("Resources/Enemy.FBX", type) &&
              type == AssetType::Model,
          "FBX format recognition");
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, "Resources"), assets.GetLastError());
    std::string error;
    const auto enemyGuid = assets.ImportModel("Resources/Enemy.fbx", &error);
    Check(!enemyGuid.empty(), error);
    const auto motionGuid = assets.ImportModel("Resources/Motion.fbx", &error);
    Check(!motionGuid.empty(), error);
    const auto mismatchGuid =
        assets.ImportModel("Resources/Mismatch.fbx", &error);
    Check(!mismatchGuid.empty(), error);
    Loaded enemy, centimeters, statics, embedded;
    Check(Load("Resources/Enemy.fbx", enemy), enemy.model.GetLastError());
    Check(enemy.model.GetBoneCount() == 1 &&
              enemy.model.GetAnimationCount() == 3,
          "Skinned FBX clips");
    Check(Load("Resources/Centimeters.fbx", centimeters),
          centimeters.model.GetLastError());
    Check(std::abs(Height(enemy) - 1.8f) < .001f &&
              std::abs(Height(enemy) - Height(centimeters)) < .001f,
          "Centimeter/meter normalization");
    ModelImportSettings scaled;
    scaled.scale = 2;
    scaled.yawDegrees = 90;
    Loaded larger;
    Check(Load("Resources/Enemy.fbx", larger, &scaled) &&
              std::abs(Height(larger) - 3.6f) < .001f,
          "Consistent correction transform");
    Check(Load("Resources/Static.fbx", statics) &&
              statics.model.GetAnimationCount() == 0,
          "Static FBX");
    Loaded binary;
    Check(Load("Resources/Binary.fbx", binary), binary.model.GetLastError());
    Check(binary.model.GetBoneCount() > 0 &&
              binary.model.GetAnimationCount() > 0,
          "Binary skeletal FBX");
    Check(Load("Resources/Embedded.fbx", embedded),
          embedded.model.GetLastError());
    std::vector<ModelImportService::Texture> images;
    Check(ModelImportService::Textures("Resources/Embedded.fbx", {}, images,
                                       error),
          error);
    Check(std::any_of(images.begin(), images.end(),
                      [](const auto &image) { return image.embedded; }),
          "Embedded texture detection");
    Loaded excess;
    Check(!Load("Resources/TooManyBones.fbx", excess) &&
              excess.model.GetLastError().find("128") != std::string::npos,
          "Bone limit must fail with explanation");
    Loaded weighted;
    Check(Load("Resources/Weights.fbx", weighted),
          weighted.model.GetLastError());
    Check(!weighted.model.GetImportWarnings().empty(),
          "Reduced weights need a warning");
    for (const auto &v : weighted.vertices) {
      float sum =
          v.boneWeights.x + v.boneWeights.y + v.boneWeights.z + v.boneWeights.w;
      Check(std::abs(sum - 1) < .001f, "Reduced weights not normalized");
    }
    ModelPose bind;
    Check(enemy.model.EvaluateAnimation(0, 0, bind), "Bind pose");
    uint32_t bone = 0;
    for (uint32_t i = 0; i < enemy.model.GetNodeCount(); ++i)
      if (enemy.model.GetNode(i)->name == "Bone0")
        bone = i;
    for (const auto &mesh : enemy.model.GetSubMeshes())
      for (const auto &offset : mesh.boneOffsets) {
        auto matrix = Multiply(
            Multiply(offset.offsetMatrix, bind.nodeModelTransforms[bone]),
            Inverse(bind.nodeModelTransforms[mesh.nodeIndex]));
        Check(Near(matrix, MakeIdentity4x4()), "Bind pose deforms the mesh");
      }
    AnimationPlayer a, b;
    a.SetModel(&enemy.model);
    b.SetModel(&enemy.model);
    AnimationPlayOptions options;
    options.loop = false;
    options.blendSeconds = .15f;
    Check(a.CrossFade("Attack", options, error) &&
              b.CrossFade("Walk", options, error),
          error);
    a.Tick(.25f);
    b.Tick(1);
    Check(a.Time() != b.Time(), "Instance animation times mixed");
    auto events = a.Tick(3);
    Check(std::count_if(events.begin(), events.end(),
                        [](const auto &e) {
                          return e.kind ==
                                 AnimationPlayer::Event::Kind::Finished;
                        }) == 1,
          "Single-play completion");
    Check(a.Tick(1).empty(), "Completion repeated");
    Loaded legacyGltf, legacyObj;
    Check(Load("Resources/LegacyGLTF/simple_skin.gltf", legacyGltf),
          legacyGltf.model.GetLastError());
    Check(legacyGltf.model.GetBoneCount() > 0 &&
              legacyGltf.model.GetAnimationCount() > 0,
          "Existing glTF skinning");
    Write("Resources/Triangle.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
    Check(Load("Resources/Triangle.obj", legacyObj) &&
              legacyObj.indices.size() == 3,
          "Existing OBJ import");
    std::cout << "PASS FBX static/binary/ASCII/embedded, OBJ/glTF, units, bind "
                 "pose, weights, limits and independent animation\n";

    // Binary revisions must work beyond the 16 MiB graph-text limit.
    std::filesystem::copy_file("Resources/Enemy.fbx", "Resources/Large.fbx");
    {
      std::ofstream large("Resources/Large.fbx",
                          std::ios::binary | std::ios::app);
      const std::string comment = "\n;" + std::string(4096, 'x');
      for (int i = 0; i < 4200; ++i)
        large << comment;
    }
    const auto largeGuid = assets.ImportModel("Resources/Large.fbx", &error);
    ModelImportService::Preview largePreview;
    Check(!largeGuid.empty() &&
              ModelImportService::PreviewEdit(assets, largeGuid, {},
                                              largePreview, error) &&
              ModelImportService::Apply(assets, largePreview, error),
          error);
    std::cout << "PASS FBX metadata and conflict fingerprints above 16 MiB\n";

    ModelImportSettings settings;
    settings.clips = {{enemy.model.GetAnimation(0)->id,
                       "Rest",
                       "",
                       "Idle",
                       .5f,
                       1.5f,
                       true,
                       {}},
                      {enemy.model.GetAnimation(1)->id,
                       "Walking",
                       motionGuid,
                       "Walk",
                       0,
                       -1,
                       true,
                       {}},
                      {enemy.model.GetAnimation(2)->id,
                       "Strike",
                       "",
                       "Attack",
                       0,
                       -1,
                       false,
                       {}}};
    ModelImportService::Preview preview;
    Check(ModelImportService::PreviewEdit(assets, enemyGuid, settings, preview,
                                          error),
          error);
    const auto source = Read("Resources/Enemy.fbx");
    Check(ModelImportService::Apply(assets, preview, error), error);
    Check(Read("Resources/Enemy.fbx") == source &&
              assets.FindGuidByPath("Resources/Enemy.fbx") == enemyGuid,
          "Import settings changed source or GUID");
    Loaded edited;
    Check(Load("Resources/Enemy.fbx", edited), edited.model.GetLastError());
    Check(edited.model.GetAnimationCount() == 3 &&
              std::abs(edited.model.GetAnimation(0)->durationSeconds - 1) <
                  .001f,
          "Clip trimming");
    ModelPose originalPose, cutPose;
    Check(enemy.model.EvaluateAnimation(0, .5f, originalPose) &&
              edited.model.EvaluateAnimation(0, 0, cutPose),
          "Clip pose");
    for (size_t i = 0; i < cutPose.nodeModelTransforms.size(); ++i)
      Check(Near(originalPose.nodeModelTransforms[i],
                 cutPose.nodeModelTransforms[i]),
            "Clip starts at wrong source time");
    const auto restId = settings.clips[0].id;
    settings.clips[0].name = "Renamed Rest";
    Check(ModelImportService::PreviewEdit(assets, enemyGuid, settings, preview,
                                          error) &&
              ModelImportService::Apply(assets, preview, error),
          error);
    Loaded renamed;
    Check(Load("Resources/Enemy.fbx", renamed), renamed.model.GetLastError());
    Check(renamed.model.FindAnimationIndex(restId) == 0 &&
              renamed.model.FindAnimationIndex("Rest") == 0 &&
              renamed.model.FindAnimationIndex("Idle") == 0,
          "Fixed clip ID or legacy alias lost on rename");
    const auto savedMeta = Read("Resources/Enemy.fbx.meta");
    settings.clips[1].sourceGuid = mismatchGuid;
    Check(!ModelImportService::PreviewEdit(assets, enemyGuid, settings, preview,
                                           error) &&
              error.find("一致") != std::string::npos,
          "Incompatible skeleton accepted");
    Check(Read("Resources/Enemy.fbx.meta") == savedMeta,
          "Invalid preview changed settings");
    Check(ModelImportService::LoadSettings("Resources/Enemy.fbx", settings,
                                           error),
          error);
    settings.clips[0].sourceTake = "Removed Take";
    Check(!ModelImportService::PreviewEdit(assets, enemyGuid, settings, preview,
                                           error) &&
              error.find("未適用") != std::string::npos,
          "Missing take silently remapped");
    Check(ModelImportService::LoadSettings("Resources/Enemy.fbx", settings,
                                           error),
          error);
    Check(ModelImportService::PreviewEdit(assets, enemyGuid, settings, preview,
                                          error),
          error);
    Write("Resources/Enemy.fbx", source + "\n; changed externally\n");
    Check(!ModelImportService::Apply(assets, preview, error) &&
              Read("Resources/Enemy.fbx.meta") == savedMeta,
          "Save-time source conflict missed");
    Write("Resources/Enemy.fbx", source);
    Check(ModelImportService::PreviewEdit(assets, enemyGuid, settings, preview,
                                          error),
          error);
    preview.settings.scale = 99;
    Check(!ModelImportService::Apply(assets, preview, error),
          "Modified preview accepted without validation");
    assets.ImportModel("Resources/Enemy.fbx", &error);
    Check(Read("Resources/Enemy.fbx.meta").find("modelImport") !=
              std::string::npos,
          "Fingerprint rewrite lost import settings");
    std::cout << "PASS clip ranges, meshless same-skeleton animation, rename "
                 "IDs, mismatch/missing-take validation and conflicts\n";

    AssetFileOperations::Plan files;
    Check(AssetFileOperations::PlanImport(assets, "Input/Textured.fbx",
                                          "Resources/Imported", files, error),
          error);
    const auto imported = files.rootDestination;
    Check(!std::filesystem::exists(imported), "Import preview wrote files");
    Check(AssetFileOperations::Apply(files, assets, error), error);
    const auto importedGuid = files.guid;
    Check(!importedGuid.empty(), "Imported model GUID");
    ModelImportSettings portable;
    Check(ModelImportService::LoadSettings(imported, portable, error), error);
    Check(!portable.textures.empty(), "Texture mappings were not saved");
    for (const auto &[key, path] : portable.textures) {
      (void)key;
      Check(!std::filesystem::path(path).is_absolute() &&
                path.find(':') == std::string::npos,
            "Author machine path persisted");
    }
    ModelImportReport report;
    Check(ModelImportService::Inspect(imported, portable, report, error),
          error);
    Check(AssetFileOperations::Undo(files, assets, error) &&
              !std::filesystem::exists(imported),
          error);
    Check(AssetFileOperations::Redo(files, assets, error), error);
    Check(assets.FindGuidByPath(imported) == importedGuid,
          "Undo/Redo changed GUID");
    AssetFileOperations::Plan move;
    const auto moved = "Resources/Moved/Textured.fbx";
    Check(AssetFileOperations::PlanMove(assets, imported, moved, move, error) &&
              AssetFileOperations::Apply(move, assets, error),
          error);
    Check(assets.FindGuidByPath(moved) == importedGuid,
          "Move changed model GUID");
    Check(ModelImportService::LoadSettings(moved, portable, error) &&
              ModelImportService::Inspect(moved, portable, report, error),
          error);
    Check(AssetFileOperations::Undo(move, assets, error), error);
    ImGui::CreateContext();
    auto &io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = ImVec2(1200, 900);
    unsigned char *pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);
    ModelImportEditor editor;
    editor.Open(assets, enemyGuid);
    ImGui::NewFrame();
    ModelImportService::Preview applied;
    Check(!editor.Draw(assets, true, applied),
          "Locked editor queued a reimport");
    ImGui::Render();
    Check(ImGui::FindWindowByName(
              "モデル・アニメーションの取り込み###Model Import") != nullptr,
          "Import settings UI missing");
    ImGui::DestroyContext();
    std::cout << "PASS portable FBX texture import, metadata, Undo/Redo, "
                 "GUID-preserving move and locked ImGui editor\n";
    return 0;
  } catch (const std::exception &e) {
    std::cerr << "FAIL: " << e.what() << '\n';
    return 1;
  }
}
