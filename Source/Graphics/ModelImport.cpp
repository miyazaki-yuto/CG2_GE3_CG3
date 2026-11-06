#include "ModelImport.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "Model.h"
#include "VisualScriptAuthoring.h"
#include "VisualScriptJson.h"
#include "VisualScriptParameters.h"
#include <algorithm>
#include <array>
#include <assimp/Importer.hpp>
#include <assimp/config.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iomanip>
#include <set>
#include <sstream>
#include <stdexcept>

namespace {
using namespace VisualScriptJson;
using J = JsonValue;
std::filesystem::path Path(const std::string &text) {
  return std::filesystem::path(std::u8string(
      reinterpret_cast<const char8_t *>(text.data()), text.size()));
}
std::string Text(const std::filesystem::path &p) {
  auto s = p.generic_u8string();
  return {reinterpret_cast<const char *>(s.data()), s.size()};
}
void Require(bool valid, const std::string &message) {
  if (!valid)
    throw std::runtime_error(message);
}
std::string Str(const J &j, const char *key, const std::string &fallback = {}) {
  const auto *v = j.Find(key);
  if (!v)
    return fallback;
  Require(v->type == J::Type::String,
          "文字列項目が不正です: " + std::string(key));
  return v->string;
}
float Num(const J &j, const char *key, float fallback) {
  const auto *v = j.Find(key);
  if (!v)
    return fallback;
  Require(v->type == J::Type::Number && std::isfinite(v->number),
          "数値項目が不正です: " + std::string(key));
  return static_cast<float>(v->number);
}
bool Flag(const J &j, const char *key, bool fallback) {
  const auto *v = j.Find(key);
  if (!v)
    return fallback;
  Require(v->type == J::Type::Boolean,
          "チェック項目が不正です: " + std::string(key));
  return v->boolean;
}
J ParseJson(const std::string &s) {
  J j;
  std::string error;
  Require(JsonParser(s).Parse(j, error), error);
  return j;
}
std::string Read(const std::string &p) {
  std::string s, e;
  Require(VisualScriptAuthoring::ReadText(p, s, e), e);
  return s;
}
std::string Revision(const std::string &p) {
  std::error_code ec;
  if (!std::filesystem::exists(Path(p), ec))
    return "missing";
  // Model and texture binaries are not subject to the graph JSON size limit.
  std::ifstream input(Path(p), std::ios::binary);
  Require(input.is_open(), "素材の指紋を読み取れません: " + p);
  uint64_t hash = 14695981039346656037ull;
  std::array<char, 65536> buffer{};
  while (input) {
    input.read(buffer.data(), buffer.size());
    for (std::streamsize i = 0; i < input.gcount(); ++i) {
      hash ^= static_cast<unsigned char>(buffer[static_cast<size_t>(i)]);
      hash *= 1099511628211ull;
    }
  }
  Require(input.eof(), "素材の指紋の読み取りに失敗しました: " + p);
  std::ostringstream result;
  result << "fnv1a64:" << std::hex << std::setw(16) << std::setfill('0')
         << hash;
  return result.str();
}
std::filesystem::path Root(std::filesystem::path p) {
  p = std::filesystem::absolute(p).parent_path();
  for (auto candidate = p; !candidate.empty();) {
    if (candidate.filename() == L"Resources")
      return candidate;
    const auto parent = candidate.parent_path();
    if (parent == candidate)
      break;
    candidate = parent;
  }
  return p;
}
bool Inside(const std::filesystem::path &root, const std::filesystem::path &p) {
  const auto relative = std::filesystem::weakly_canonical(p).lexically_relative(
      std::filesystem::weakly_canonical(root));
  return !relative.empty() && !relative.is_absolute() &&
         *relative.begin() != L"..";
}
std::string ResolveGuid(const std::string &model, const std::string &guid) {
  std::string result;
  for (const auto &e :
       std::filesystem::recursive_directory_iterator(Root(Path(model)))) {
    if (!e.is_regular_file() || e.path().extension() != L".meta")
      continue;
    try {
      auto j = ParseJson(Read(Text(e.path())));
      if (Str(j, "guid") == guid) {
        auto p = e.path();
        p.replace_extension();
        Require(result.empty(),
                "追加アニメーションのGUIDが重複しています: " + guid);
        result = Text(p);
      }
    } catch (const std::exception &error) {
      if (std::string(error.what()).find("GUIDが重複") != std::string::npos)
        throw;
    }
  }
  Require(!result.empty(), "追加アニメーションのGUIDを解決できません: " + guid);
  return result;
}
std::string AssetIdentity(const std::string &path) {
  std::error_code ec;
  if (std::filesystem::exists(Path(path + ".meta"), ec)) {
    auto j = ParseJson(Read(path + ".meta"));
    const auto id = Str(j, "guid");
    if (!id.empty())
      return id;
  }
  return Text(Path(path).filename());
}
Matrix4x4 FbxAxis(const aiScene &scene) {
  int up = 1, upSign = 1, front = 2, frontSign = 1, right = 0, rightSign = 1;
  if (scene.mMetaData) {
    scene.mMetaData->Get<int>("UpAxis", up);
    scene.mMetaData->Get<int>("UpAxisSign", upSign);
    scene.mMetaData->Get<int>("FrontAxis", front);
    scene.mMetaData->Get<int>("FrontAxisSign", frontSign);
    scene.mMetaData->Get<int>("CoordAxis", right);
    scene.mMetaData->Get<int>("CoordAxisSign", rightSign);
  }
  Require(up >= 0 && up < 3 && front >= 0 && front < 3 && right >= 0 &&
              right < 3 && up != front && up != right && front != right,
          "FBXの座標軸設定が不正です。");
  Require(std::abs(upSign) == 1 && std::abs(frontSign) == 1 &&
              std::abs(rightSign) == 1,
          "FBXの軸方向が不正です。");
  float basis[3][3]{};
  basis[0][right] = static_cast<float>(rightSign);
  basis[1][up] = static_cast<float>(upSign);
  basis[2][front] = static_cast<float>(frontSign);
  auto matrix = MakeIdentity4x4();
  for (int row = 0; row < 3; ++row)
    for (int col = 0; col < 3; ++col)
      matrix.m[col][row] =
          basis[row][col] * (row == 2 ? -1.f : 1.f) * (col == 2 ? -1.f : 1.f);
  return matrix;
}
bool IsFbx(const std::string &path) {
  auto ext = Text(Path(path).extension());
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return ext == ".fbx";
}
bool MatrixClose(const Matrix4x4 &a, const aiMatrix4x4 &b) {
  const float values[16] = {b.a1, b.b1, b.c1, b.d1, b.a2, b.b2, b.c2, b.d2,
                            b.a3, b.b3, b.c3, b.d3, b.a4, b.b4, b.c4, b.d4};
  for (int i = 0; i < 16; ++i)
    if (!std::isfinite(values[i]) || std::abs(a.m[i / 4][i % 4] - values[i]) >
                                         0.002f * (1 + std::abs(values[i])))
      return false;
  return true;
}
template <class Key> void ValidateKeys(const std::vector<Key> &keys) {
  float previous = -1;
  for (const auto &k : keys) {
    Require(std::isfinite(k.timeSeconds) && k.timeSeconds >= 0 &&
                k.timeSeconds >= previous,
            "アニメーションのキー時刻が不正です。");
    previous = k.timeSeconds;
  }
}
ModelAnimationClip
ConvertClip(const aiAnimation &a, double fallback,
            const std::function<uint32_t(const std::string &)> &node) {
  ModelAnimationClip clip;
  clip.name = a.mName.length ? a.mName.C_Str() : "Animation";
  const double ticks = a.mTicksPerSecond > 0 ? a.mTicksPerSecond : fallback;
  Require(std::isfinite(ticks) && ticks > 0,
          "アニメーションの時間単位が不正です。");
  double start = 0;
  for (unsigned i = 0; i < a.mNumChannels; ++i) {
    const auto &c = *a.mChannels[i];
    if (c.mNumPositionKeys)
      start = (std::min)(start, c.mPositionKeys[0].mTime);
    if (c.mNumRotationKeys)
      start = (std::min)(start, c.mRotationKeys[0].mTime);
    if (c.mNumScalingKeys)
      start = (std::min)(start, c.mScalingKeys[0].mTime);
  }
  clip.durationSeconds = static_cast<float>((a.mDuration - start) / ticks);
  for (unsigned i = 0; i < a.mNumChannels; ++i) {
    const auto &c = *a.mChannels[i];
    ModelAnimationChannel out;
    out.nodeIndex = node(c.mNodeName.C_Str());
    for (unsigned k = 0; k < c.mNumPositionKeys; ++k) {
      const auto &key = c.mPositionKeys[k];
      Require(std::isfinite(key.mValue.x) && std::isfinite(key.mValue.y) &&
                  std::isfinite(key.mValue.z),
              "位置キーが不正です。");
      out.positions.push_back({static_cast<float>((key.mTime - start) / ticks),
                               {key.mValue.x, key.mValue.y, key.mValue.z}});
    }
    for (unsigned k = 0; k < c.mNumRotationKeys; ++k) {
      const auto &key = c.mRotationKeys[k];
      const auto &q = key.mValue;
      const auto length = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
      Require(std::isfinite(length) && length > 1e-12f, "回転キーが不正です。");
      auto inv = 1 / std::sqrt(length);
      out.rotations.push_back({static_cast<float>((key.mTime - start) / ticks),
                               {q.x * inv, q.y * inv, q.z * inv, q.w * inv}});
    }
    for (unsigned k = 0; k < c.mNumScalingKeys; ++k) {
      const auto &key = c.mScalingKeys[k];
      Require(std::isfinite(key.mValue.x) && std::isfinite(key.mValue.y) &&
                  std::isfinite(key.mValue.z),
              "拡縮キーが不正です。");
      out.scales.push_back({static_cast<float>((key.mTime - start) / ticks),
                            {key.mValue.x, key.mValue.y, key.mValue.z}});
    }
    ValidateKeys(out.positions);
    ValidateKeys(out.rotations);
    ValidateKeys(out.scales);
    for (const auto &k : out.positions)
      clip.durationSeconds = (std::max)(clip.durationSeconds, k.timeSeconds);
    for (const auto &k : out.rotations)
      clip.durationSeconds = (std::max)(clip.durationSeconds, k.timeSeconds);
    for (const auto &k : out.scales)
      clip.durationSeconds = (std::max)(clip.durationSeconds, k.timeSeconds);
    clip.channels.push_back(std::move(out));
  }
  Require(std::isfinite(clip.durationSeconds) && clip.durationSeconds >= 0,
          "クリップの長さが不正です。");
  return clip;
}
} // namespace

bool ModelImportSettings::Validate(std::string &error) const {
  try {
    Require(std::isfinite(scale) && scale > 0 && scale <= 10000,
            "モデル倍率は0より大きく10000以下にしてください。");
    Require(std::isfinite(yawDegrees) && std::abs(yawDegrees) <= 3600,
            "正面方向の角度が不正です。");
    Require(std::isfinite(fallbackTicksPerSecond) &&
                fallbackTicksPerSecond > 0 && fallbackTicksPerSecond <= 100000,
            "不明時の時間単位が不正です。");
    Require(std::isfinite(displayFps) && displayFps > 0 && displayFps <= 1000,
            "表示FPSが不正です。");
    Require(clips.size() <= 256 && textures.size() <= 1024,
            "取り込み設定の上限を超えています。");
    std::set<std::string> ids, names;
    for (const auto &c : clips) {
      Require(!c.id.empty() && c.id.size() <= 128 && ids.insert(c.id).second,
              "クリップIDが空か重複しています。");
      Require(!c.name.empty() && c.name.size() <= 256 &&
                  names.insert(c.name).second,
              "クリップ名が空か重複しています。");
      Require(std::isfinite(c.start) && c.start >= 0 && std::isfinite(c.end) &&
                  (c.end == -1 || c.end > c.start),
              "クリップ区間が不正です。");
      Require(!c.sourceTake.empty(), "元クリップを指定してください。");
      Require(c.aliases.size() <= 64, "旧クリップ名の上限を超えています。");
    }
    std::map<std::string, std::string> references;
    for (const auto &clip : clips) {
      auto keys = clip.aliases;
      keys.push_back(clip.id);
      keys.push_back(clip.name);
      for (const auto &key : keys) {
        Require(!key.empty() && key.size() <= 1024,
                "クリップの名称・旧名称が不正です。");
        auto [found, inserted] = references.emplace(key, clip.id);
        Require(inserted || found->second == clip.id,
                "クリップの名称・旧名称が別のクリップと重複します: " + key);
      }
    }
    for (const auto &[key, value] : textures) {
      Require(!key.empty() && !value.empty() && !Path(value).is_absolute() &&
                  value.find(':') == std::string::npos,
              "画像の対応先は相対パスで指定してください。");
    }
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
std::string ModelImportSettings::ToJson() const {
  using namespace VisualScriptJson;
  auto root = Object(), list = Array(), images = Object();
  for (const auto &[k, v] : textures)
    images.object[k] = String(v);
  for (const auto &c : clips) {
    auto item = Object(), aliases = Array();
    for (const auto &alias : c.aliases)
      aliases.array.push_back(String(alias));
    item.object = {{"id", String(c.id)},
                   {"name", String(c.name)},
                   {"sourceGuid", String(c.sourceGuid)},
                   {"take", String(c.sourceTake)},
                   {"start", Number(c.start)},
                   {"end", Number(c.end)},
                   {"loop", Boolean(c.loop)},
                   {"aliases", aliases}};
    list.array.push_back(std::move(item));
  }
  root.object = {{"version", Number(1)},
                 {"automaticUnits", Boolean(automaticUnits)},
                 {"animations", Boolean(animations)},
                 {"preservePivots", Boolean(preservePivots)},
                 {"scale", Number(scale)},
                 {"yawDegrees", Number(yawDegrees)},
                 {"fallbackTicksPerSecond", Number(fallbackTicksPerSecond)},
                 {"displayFps", Number(displayFps)},
                 {"textures", images},
                 {"clips", list}};
  return Dump(root);
}
bool ModelImportSettings::Parse(const std::string &text,
                                ModelImportSettings &result,
                                std::string &error) {
  try {
    const auto j = ParseJson(text);
    Require(j.type == J::Type::Object && Num(j, "version", 1) == 1,
            "モデル取り込み設定の形式が未対応です。");
    ModelImportSettings s;
    s.automaticUnits = Flag(j, "automaticUnits", true);
    s.animations = Flag(j, "animations", true);
    s.preservePivots = Flag(j, "preservePivots", true);
    s.scale = Num(j, "scale", 1);
    s.yawDegrees = Num(j, "yawDegrees", 0);
    s.fallbackTicksPerSecond = Num(j, "fallbackTicksPerSecond", 25);
    s.displayFps = Num(j, "displayFps", 30);
    if (const auto *t = j.Find("textures")) {
      Require(t->type == J::Type::Object, "画像設定が不正です。");
      for (const auto &[k, v] : t->object) {
        Require(v.type == J::Type::String, "画像パスが不正です。");
        s.textures[k] = v.string;
      }
    }
    if (const auto *a = j.Find("clips")) {
      Require(a->type == J::Type::Array, "クリップ一覧が不正です。");
      for (const auto &v : a->array) {
        ModelImportClip c;
        c.id = Str(v, "id");
        c.name = Str(v, "name");
        c.sourceGuid = Str(v, "sourceGuid");
        c.sourceTake = Str(v, "take");
        c.start = Num(v, "start", 0);
        c.end = Num(v, "end", -1);
        c.loop = Flag(v, "loop", true);
        if (const auto *aliases = v.Find("aliases")) {
          Require(aliases->type == J::Type::Array, "旧名称の形式が不正です。");
          for (const auto &alias : aliases->array) {
            Require(alias.type == J::Type::String, "旧名称が不正です。");
            c.aliases.push_back(alias.string);
          }
        }
        s.clips.push_back(std::move(c));
      }
    }
    if (!s.Validate(error))
      return false;
    result = std::move(s);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ModelImportService::FbxAvailable() {
  Assimp::Importer i;
  return i.IsExtensionSupported(".fbx");
}
bool ModelImportService::LoadSettings(const std::string &path,
                                      ModelImportSettings &s,
                                      std::string &error) {
  s = {};
  try {
    std::error_code ec;
    if (!std::filesystem::exists(Path(path + ".meta"), ec)) {
      error.clear();
      return true;
    }
    const auto j = ParseJson(Read(path + ".meta"));
    if (const auto *v = j.Find("modelImport"))
      return ModelImportSettings::Parse(Dump(*v), s, error);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ModelImportService::Metadata(const std::string &path,
                                  const ModelImportSettings &s,
                                  std::string &text, std::string &error) {
  try {
    if (!s.Validate(error))
      return false;
    auto j = ParseJson(Read(path + ".meta"));
    Require(!Str(j, "guid").empty() && Str(j, "type") == "Model",
            "登録済みモデルの.metaが必要です。");
    j.object["fileSize"] =
        Number(static_cast<double>(std::filesystem::file_size(Path(path))));
    j.object["contentHash"] = String(Revision(path).substr(8));
    j.object["modelImport"] = ParseJson(s.ToJson());
    text = Dump(j, true) + "\n";
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
unsigned ModelImportService::Configure(Assimp::Importer &importer,
                                       const std::string &path,
                                       const ModelImportSettings &s) {
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_READ_ANIMATIONS, s.animations);
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_READ_WEIGHTS, true);
  // Assimp's built-in axis correction skips meshless FBX scenes. Apply the
  // same explicit root basis to meshes and animation-only sources below.
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_IGNORE_UP_DIRECTION, true);
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_PRESERVE_PIVOTS,
                           s.preservePivots);
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_READ_CAMERAS, false);
  importer.SetPropertyBool(AI_CONFIG_IMPORT_FBX_READ_LIGHTS, false);
  auto ext = Text(Path(path).extension());
  std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return ext == ".fbx" && s.automaticUnits ? aiProcess_GlobalScale : 0u;
}
std::string ModelImportService::TextureKey(const std::string &material,
                                           int type) {
  return material + ":" + std::to_string(type);
}
std::string ModelImportService::ResolveTexture(const std::string &model,
                                               const std::string &imported,
                                               const std::string &key,
                                               const ModelImportSettings &s) {
  auto folder = std::filesystem::absolute(Path(model)).parent_path();
  if (const auto it = s.textures.find(key); it != s.textures.end()) {
    auto target = (folder / Path(it->second)).lexically_normal();
    Require(Inside(Root(Path(model)), target),
            "画像の対応先が素材フォルダー外です。");
    return Text(target);
  }
  auto normalized = imported;
  std::replace(normalized.begin(), normalized.end(), '\\', '/');
  auto p = Path(normalized);
  if (p.is_relative())
    p = folder / p;
  if (std::filesystem::is_regular_file(p))
    return Text(p.lexically_normal());
  for (const auto &candidate :
       {folder / Path(normalized).filename(),
        folder / L"Textures" / Path(normalized).filename()})
    if (std::filesystem::is_regular_file(candidate))
      return Text(candidate);
  return Text(p.lexically_normal());
}
bool ModelImportService::Textures(const std::string &path,
                                  const ModelImportSettings &settings,
                                  std::vector<Texture> &result,
                                  std::string &error) {
  result.clear();
  try {
    Assimp::Importer importer;
    auto flags = Configure(importer, path, settings);
    const auto *scene =
        importer.ReadFile(path, flags | aiProcess_ValidateDataStructure);
    Require(scene,
            "画像参照を読めません: " + std::string(importer.GetErrorString()));
    for (unsigned m = 0; m < scene->mNumMaterials; ++m) {
      const auto &material = *scene->mMaterials[m];
      aiString name;
      material.Get(AI_MATKEY_NAME, name);
      const std::string label =
          name.length ? name.C_Str() : "Material_" + std::to_string(m);
      for (int t = 1; t <= static_cast<int>(aiTextureType_UNKNOWN); ++t) {
        const auto type = static_cast<aiTextureType>(t);
        for (unsigned n = 0; n < material.GetTextureCount(type); ++n) {
          aiString image;
          if (material.GetTexture(type, n, &image) != AI_SUCCESS)
            continue;
          Texture v;
          v.key = TextureKey(label, t);
          v.original = image.C_Str();
          v.embedded = scene->GetEmbeddedTexture(image.C_Str()) != nullptr;
          if (!v.embedded)
            v.path = ResolveTexture(path, v.original, v.key, settings);
          result.push_back(std::move(v));
        }
      }
    }
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ModelImportService::Finish(Model &model, const aiScene &scene,
                                const ModelImportSettings &settings,
                                const std::string &path, std::string &error) {
  try {
    model.importWarnings_.clear();
    model.importTransform_ = Multiply(
        MakeScaleMatrix({settings.scale, settings.scale, settings.scale}),
        MakeRotateYMatrix(settings.yawDegrees * 3.14159265358979323846f / 180));
    if (IsFbx(path))
      model.importTransform_ = Multiply(FbxAxis(scene), model.importTransform_);
    std::map<std::string, std::vector<uint32_t>> lookup;
    for (uint32_t i = 0; i < model.nodes_.size(); ++i)
      lookup[model.nodes_[i].name].push_back(i);
    const auto node = [&](const std::string &name) {
      auto it = lookup.find(name);
      Require(it != lookup.end(), "対象ノードが見つかりません: " + name);
      Require(it->second.size() == 1,
              "同名ノードを一意に特定できません: " + name);
      return it->second.front();
    };
    for (const auto &bone : model.bones_)
      node(bone.name);
    size_t reducedVertices = 0;
    for (unsigned m = 0; m < scene.mNumMeshes; ++m) {
      const auto &mesh = *scene.mMeshes[m];
      std::vector<unsigned> influences(mesh.mNumVertices);
      for (unsigned v = 0; v < mesh.mNumVertices; ++v)
        Require(std::isfinite(mesh.mVertices[v].x) &&
                    std::isfinite(mesh.mVertices[v].y) &&
                    std::isfinite(mesh.mVertices[v].z),
                "頂点座標が不正です。");
      for (unsigned b = 0; b < mesh.mNumBones; ++b)
        for (unsigned w = 0; w < mesh.mBones[b]->mNumWeights; ++w) {
          const auto &weight = mesh.mBones[b]->mWeights[w];
          Require(weight.mVertexId < mesh.mNumVertices &&
                      std::isfinite(weight.mWeight) && weight.mWeight >= 0,
                  "ボーンのウェイト・頂点参照が不正です。");
          if (weight.mWeight > 0)
            ++influences[weight.mVertexId];
        }
      reducedVertices += static_cast<size_t>(
          std::count_if(influences.begin(), influences.end(),
                        [](unsigned n) { return n > 4; }));
    }
    if (reducedVertices)
      model.importWarnings_.push_back(
          std::to_string(reducedVertices) +
          "頂点のウェイトを上位4本へ削減し、正規化しました。");
    std::vector<ModelAnimationClip> raw;
    std::map<std::string, uint32_t> takeCounts;
    if (settings.animations)
      for (unsigned i = 0; i < scene.mNumAnimations; ++i) {
        auto clip = ConvertClip(*scene.mAnimations[i],
                                settings.fallbackTicksPerSecond, node);
        if (!scene.mAnimations[i]->mName.length)
          clip.name = "Animation_" + std::to_string(i);
        Require(++takeCounts[clip.name] == 1,
                "元クリップ名が重複しています: " + clip.name);
        clip.id = VisualScriptParameters::LegacyId(
            "model-clip-v1", AssetIdentity(path) + ":" + clip.name);
        raw.push_back(std::move(clip));
      }
    model.animations_ = raw;
    if (settings.animations && !settings.clips.empty()) {
      std::map<std::string, std::vector<ModelAnimationClip>> external;
      std::vector<ModelAnimationClip> selected;
      for (const auto &definition : settings.clips) {
        const auto *clips = &raw;
        if (!definition.sourceGuid.empty()) {
          if (!external.contains(definition.sourceGuid)) {
            const auto source = ResolveGuid(path, definition.sourceGuid);
            Assimp::Importer importer;
            auto options = settings;
            options.animations = true;
            const auto *imported =
                importer.ReadFile(source, Configure(importer, source, options) |
                                              aiProcess_ConvertToLeftHanded |
                                              aiProcess_ValidateDataStructure);
            Require(imported && imported->mRootNode,
                    "追加アニメーションを読めません: " + source + " / " +
                        importer.GetErrorString());
            if (IsFbx(path) && IsFbx(source)) {
              const auto targetAxis = FbxAxis(scene),
                         sourceAxis = FbxAxis(*imported);
              for (int row = 0; row < 4; ++row)
                for (int col = 0; col < 4; ++col)
                  Require(std::abs(targetAxis.m[row][col] -
                                   sourceAxis.m[row][col]) < .0001f,
                          "追加FBXの座標軸が異なります。同じ軸設定で書き出して"
                          "ください。");
            }
            std::map<std::string, std::vector<const aiNode *>> sourceNodes;
            const auto visit = [&](auto &&self, const aiNode *n) -> void {
              sourceNodes[n->mName.C_Str()].push_back(n);
              for (unsigned k = 0; k < n->mNumChildren; ++k)
                self(self, n->mChildren[k]);
            };
            visit(visit, imported->mRootNode);
            for (const auto &bone : model.bones_) {
              int index = static_cast<int>(bone.nodeIndex);
              while (index >= 0) {
                const auto &target = model.nodes_[static_cast<size_t>(index)];
                auto found = sourceNodes.find(target.name);
                Require(found != sourceNodes.end() && found->second.size() == 1,
                        "追加FBXの骨格ノードが不足・重複しています: " +
                            target.name);
                const auto *from = found->second.front();
                Require(
                    MatrixClose(target.localTransform, from->mTransformation),
                    "追加FBXのバインド姿勢・単位が一致しません: " +
                        target.name);
                const auto parent =
                    target.parentIndex >= 0
                        ? model.nodes_[static_cast<size_t>(target.parentIndex)]
                              .name
                        : std::string{};
                Require((from->mParent
                             ? std::string(from->mParent->mName.C_Str())
                             : std::string{}) == parent,
                        "追加FBXの親子関係が一致しません: " + target.name);
                index = target.parentIndex;
              }
            }
            auto &out = external[definition.sourceGuid];
            std::set<std::string> names;
            for (unsigned i = 0; i < imported->mNumAnimations; ++i) {
              auto clip = ConvertClip(
                  *imported->mAnimations[i], settings.fallbackTicksPerSecond,
                  [&](const std::string &name) {
                    const auto target = node(name);
                    const auto foundNode = sourceNodes.find(name);
                    Require(foundNode != sourceNodes.end() &&
                                foundNode->second.size() == 1 &&
                                MatrixClose(
                                    model.nodes_[target].localTransform,
                                    foundNode->second.front()->mTransformation),
                            "追加FBXのアニメーション対象・バインド姿勢が一致し"
                            "ません: " +
                                name);
                    return target;
                  });
              if (!imported->mAnimations[i]->mName.length)
                clip.name = "Animation_" + std::to_string(i);
              Require(names.insert(clip.name).second,
                      "追加FBXの元クリップ名が重複しています。");
              out.push_back(std::move(clip));
            }
          }
          clips = &external.at(definition.sourceGuid);
        }
        const auto found =
            std::find_if(clips->begin(), clips->end(), [&](const auto &c) {
              return c.name == definition.sourceTake ||
                     c.id == definition.sourceTake;
            });
        Require(found != clips->end(),
                "未適用：元クリップが見つかりません: " + definition.sourceTake);
        const auto end =
            definition.end < 0 ? found->durationSeconds : definition.end;
        Require(
            definition.start < end && end <= found->durationSeconds + 0.0001f,
            "未適用：クリップ区間が元の長さを超えています: " + definition.name);
        auto clipped = *found;
        clipped.id = definition.id;
        clipped.name = definition.name;
        clipped.aliases = definition.aliases;
        clipped.defaultLoop = definition.loop;
        clipped.sourceStartSeconds = definition.start;
        clipped.sourceEndSeconds = end;
        // Keep source keys intact and shift sampling into the requested
        // interval.
        clipped.durationSeconds = end - definition.start;
        selected.push_back(std::move(clipped));
      }
      model.animations_ = std::move(selected);
    }
    AnimationLocalPose bind;
    bind.nodes.resize(model.nodes_.size());
    for (size_t i = 0; i < model.nodes_.size(); ++i)
      bind.nodes[i] = {model.nodes_[i].bindTranslation,
                       model.nodes_[i].bindScale, model.nodes_[i].bindRotation,
                       true};
    ModelPose pose;
    Require(model.BuildAnimationPose(bind, pose), "骨格の親子関係が不正です。");
    for (size_t i = 0; i < model.nodes_.size(); ++i)
      model.nodes_[i].modelTransform = pose.nodeModelTransforms[i];
    for (auto &mesh : model.subMeshes_)
      mesh.nodeTransform = pose.nodeModelTransforms[mesh.nodeIndex];
    float bindDifference = 0;
    for (const auto &mesh : model.subMeshes_)
      for (const auto &bone : mesh.boneOffsets) {
        const auto matrix = Multiply(
            Multiply(bone.offsetMatrix,
                     pose.nodeModelTransforms[model.bones_[bone.boneIndex]
                                                  .nodeIndex]),
            Inverse(pose.nodeModelTransforms[mesh.nodeIndex]));
        for (int row = 0; row < 4; ++row)
          for (int col = 0; col < 4; ++col) {
            Require(std::isfinite(matrix.m[row][col]),
                    "バインド姿勢のスキニング行列が不正です。");
            bindDifference =
                (std::max)(bindDifference, std::abs(matrix.m[row][col] -
                                                    (row == col ? 1.f : 0.f)));
          }
      }
    if (bindDifference > .02f)
      model.importWarnings_.push_back(
          "バインド姿勢のスキニング変換に差があります。モデルの初期姿勢と書き出"
          "し設定を確認してください。");
    for (unsigned i = 0; i < scene.mNumAnimations; ++i)
      if (scene.mAnimations[i]->mTicksPerSecond <= 0)
        model.importWarnings_.push_back("元アニメーションの時間単位が不明なため"
                                        "、設定したTicks/秒を使用しています。");
    for (const auto &material : model.materials_)
      for (const auto &texture :
           {material.texturePath, material.normalTexturePath,
            material.metallicRoughnessTexturePath})
        if (!texture.empty() && !model.embeddedTextures_.contains(texture) &&
            !std::filesystem::is_regular_file(Path(texture)))
          model.importWarnings_.push_back(
              "画像が見つかりません。取り込み設定で対応付けてください: " +
              material.name);
    if (model.animations_.empty() && settings.animations)
      model.importWarnings_.push_back(
          "このモデルには再生できるアニメーションがありません。");
    if (!settings.automaticUnits)
      model.importWarnings_.push_back(
          "自動単位変換は無効です。大きさをプレビューで確認してください。");
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ModelImportService::Inspect(const std::string &path,
                                 const ModelImportSettings &settings,
                                 ModelImportReport &report,
                                 std::string &error) {
  report = {};
  if (!settings.Validate(error))
    return false;
  Model model;
  std::vector<TextureVertexData> vertices;
  std::vector<uint32_t> indices;
  std::string image;
  if (!model.LoadModelFile(path, vertices, indices, image, &settings)) {
    error = model.GetLastError();
    return false;
  }
  report.vertices = static_cast<uint32_t>(vertices.size());
  report.indices = static_cast<uint32_t>(indices.size());
  report.meshes = model.GetSubMeshCount();
  report.bones = model.GetBoneCount();
  report.warnings = model.importWarnings_;
  for (const auto &clip : model.animations_)
    report.clips.push_back({clip.id, clip.name, clip.durationSeconds});
  std::vector<Texture> textures;
  if (!Textures(path, settings, textures, error))
    return false;
  for (const auto &t : textures)
    if (!t.embedded && !std::filesystem::is_regular_file(Path(t.path))) {
      error = "参照画像が見つかりません: " + t.key + " / " + t.original;
      return false;
    }
  error.clear();
  return true;
}
bool ModelImportService::PreviewEdit(AssetManager &assets,
                                     const std::string &guid,
                                     const ModelImportSettings &requested,
                                     Preview &preview, std::string &error) {
  preview = {};
  try {
    const auto *asset = assets.FindAsset(guid);
    Require(asset && asset->type == AssetType::Model,
            "モデルを選択してください。");
    Preview p;
    p.guid = guid;
    p.path = asset->filePath;
    p.settings = requested;
    ModelImportSettings old;
    Require(LoadSettings(p.path, old, error), error);
    for (auto &clip : p.settings.clips)
      for (const auto &original : old.clips)
        if (clip.id == original.id && clip.name != original.name) {
          if (std::find(clip.aliases.begin(), clip.aliases.end(),
                        original.name) == clip.aliases.end())
            clip.aliases.push_back(original.name);
        }
    std::vector<ModelImportReport::Clip> originalTakes;
    Require(ListTakes(p.path, p.settings, originalTakes, error), error);
    for (auto &clip : p.settings.clips)
      for (const auto &take : originalTakes)
        if (clip.id == take.id && clip.name != take.name &&
            std::find(clip.aliases.begin(), clip.aliases.end(), take.name) ==
                clip.aliases.end())
          clip.aliases.push_back(take.name);
    p.sourceRevision = Revision(p.path);
    p.metaRevision = Revision(p.path + ".meta");
    Require(Inspect(p.path, p.settings, p.report, error), error);
    std::vector<Texture> textures;
    Require(Textures(p.path, p.settings, textures, error), error);
    for (const auto &t : textures)
      if (!t.embedded) {
        Require(Inside(Path(assets.GetAssetRootDirectory()), Path(t.path)),
                "共有する画像はResources内へ取り込んでください。");
        p.dependencies[t.path] = Revision(t.path);
      }
    for (const auto &clip : p.settings.clips)
      if (!clip.sourceGuid.empty()) {
        const auto *source = assets.FindAsset(clip.sourceGuid);
        Require(source && source->type == AssetType::Model,
                "追加アニメーションは登録済みモデルを指定してください。");
        p.dependencies[source->filePath] = Revision(source->filePath);
        p.dependencies[source->filePath + ".meta"] =
            Revision(source->filePath + ".meta");
      }
    if (old.ToJson() != p.settings.ToJson())
      p.changes.push_back("共有モデルの取り込み設定を変更します。同じGUIDを使う"
                          "すべての配置へ反映します。");
    else
      p.changes.push_back("保存済みの設定でモデルを再取り込みします。");
    p.changes.push_back("配置・個別材質設定を保持し、編集用アニメーションのプレ"
                        "ビューを初期化します。");
    Require(Revision(p.path) == p.sourceRevision &&
                Revision(p.path + ".meta") == p.metaRevision,
            "確認中にモデルが変更されました。再確認してください。");
    p.settingsJson = p.settings.ToJson();
    p.valid = true;
    preview = std::move(p);
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
bool ModelImportService::Apply(AssetManager &assets, const Preview &p,
                               std::string &error) {
  if (!p.valid || p.settings.ToJson() != p.settingsJson) {
    error = "取り込み内容を確認してください。";
    return false;
  }
  try {
    Require(assets.GetAssetPath(p.guid) == p.path &&
                Revision(p.path) == p.sourceRevision &&
                Revision(p.path + ".meta") == p.metaRevision,
            "確認後にモデルまたは取り込み設定が変更されました。再確認してくださ"
            "い。");
    for (const auto &[path, revision] : p.dependencies)
      Require(Revision(path) == revision,
              "確認後に依存素材が変更されました: " + path);
    const auto before = Read(p.path + ".meta");
    std::string after;
    Require(Metadata(p.path, p.settings, after, error), error);
    Require(VisualScriptAuthoring::WriteText(p.path + ".meta", after, error),
            error);
    if (!assets.ReloadModel(p.guid, &error)) {
      std::string restore;
      VisualScriptAuthoring::WriteText(p.path + ".meta", before, restore);
      if (!restore.empty())
        error += " / 設定の復元: " + restore;
      return false;
    }
    assets.RefreshAssets();
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}

void Model::SwapImportedData(Model &other) {
  using std::swap;
  swap(boundsMin_, other.boundsMin_);
  swap(boundsMax_, other.boundsMax_);
  swap(hasBounds_, other.hasBounds_);
  swap(vertexResource_, other.vertexResource_);
  swap(vertexBufferView_, other.vertexBufferView_);
  swap(vertexCount_, other.vertexCount_);
  swap(indexResource_, other.indexResource_);
  swap(indexBufferView_, other.indexBufferView_);
  swap(indexCount_, other.indexCount_);
  swap(rayTracingTriangles_, other.rayTracingTriangles_);
  swap(materials_, other.materials_);
  swap(subMeshes_, other.subMeshes_);
  swap(nodes_, other.nodes_);
  swap(bones_, other.bones_);
  swap(animations_, other.animations_);
  swap(embeddedTextures_, other.embeddedTextures_);
  swap(sourcePath_, other.sourcePath_);
  swap(materialTexturePath_, other.materialTexturePath_);
  swap(importTransform_, other.importTransform_);
  swap(importWarnings_, other.importWarnings_);
  lastError_.clear();
  ++importRevision_;
}
bool AssetManager::ReloadModel(const AssetGuid &guid,
                               std::string *errorMessage) {
  const auto *asset = FindAsset(guid);
  if (!asset || asset->type != AssetType::Model) {
    SetError("再取り込みするモデルがありません。", errorMessage);
    return false;
  }
  ModelImportSettings settings;
  ModelImportReport report;
  std::string error;
  if (!ModelImportService::LoadSettings(asset->filePath, settings, error) ||
      !ModelImportService::Inspect(asset->filePath, settings, report, error)) {
    SetError(error, errorMessage);
    return false;
  }
  // Validate every retained binding before recording any GPU uploads. A
  // rejected candidate must not leave commands targeting destroyed buffers.
  Model checked;
  std::vector<TextureVertexData> vertices;
  std::vector<uint32_t> indices;
  std::string texture;
  if (!checked.LoadModelFile(asset->filePath, vertices, indices, texture)) {
    SetError(checked.GetLastError(), errorMessage);
    return false;
  }
  for (const auto &[key, model] : modelCache_)
    if (key == guid + "|Sky" || key == guid + "|Object") {
      if (model->GetMaterialCount() != checked.GetMaterialCount()) {
        SetError("材質スロット数が変わりました。個別設定を保護するため別アセッ"
                 "トとして取り込んでください。",
                 errorMessage);
        return false;
      }
      for (uint32_t i = 0; i < model->GetMaterialCount(); ++i)
        if (model->GetMaterial(i)->name != checked.GetMaterial(i)->name) {
          SetError("材質スロットの名前・順序が変わりました。別アセットとして取"
                   "り込んでください。",
                   errorMessage);
          return false;
        }
      for (uint32_t i = 0; i < model->GetAnimationCount(); ++i) {
        const auto *clip = model->GetAnimation(i);
        if (checked.FindAnimationIndex(clip->id.empty() ? clip->name
                                                        : clip->id) < 0) {
          SetError(
              "既存クリップが失われます。固定IDを維持して設定してください: " +
                  clip->name,
              errorMessage);
          return false;
        }
      }
    }
  std::vector<std::pair<std::shared_ptr<Model>, std::unique_ptr<Model>>>
      prepared;
  for (const auto &[key, model] : modelCache_)
    if (key == guid + "|Sky" || key == guid + "|Object") {
      auto replacement = model->IsSkySphere()
                             ? graphics_->CreateSkySphereModel(asset->filePath)
                             : graphics_->CreateModel(asset->filePath);
      if (!replacement) {
        SetError("GPUモデルの再取り込みに失敗しました。", errorMessage);
        return false;
      }
      prepared.emplace_back(model, std::move(replacement));
    }
  if (!prepared.empty())
    graphics_->FlushGpu();
  for (auto &[model, replacement] : prepared)
    model->SwapImportedData(*replacement);
  ++revision_;
  lastError_.clear();
  if (errorMessage)
    errorMessage->clear();
  return true;
}
bool ModelImportService::ListTakes(const std::string &path,
                                   const ModelImportSettings &settings,
                                   std::vector<ModelImportReport::Clip> &list,
                                   std::string &error) {
  list.clear();
  try {
    auto options = settings;
    options.animations = true;
    Assimp::Importer importer;
    const auto *scene =
        importer.ReadFile(path, Configure(importer, path, options) |
                                    aiProcess_ValidateDataStructure);
    Require(scene, "元クリップを読めません: " +
                       std::string(importer.GetErrorString()));
    std::set<std::string> names;
    for (unsigned i = 0; i < scene->mNumAnimations; ++i) {
      auto clip =
          ConvertClip(*scene->mAnimations[i], options.fallbackTicksPerSecond,
                      [](const auto &) { return 0u; });
      if (!scene->mAnimations[i]->mName.length)
        clip.name = "Animation_" + std::to_string(i);
      Require(names.insert(clip.name).second, "元クリップ名が重複しています。");
      list.push_back(
          {VisualScriptParameters::LegacyId(
               "model-clip-v1", AssetIdentity(path) + ":" + clip.name),
           clip.name, clip.durationSeconds});
    }
    error.clear();
    return true;
  } catch (const std::exception &e) {
    error = e.what();
    return false;
  }
}
