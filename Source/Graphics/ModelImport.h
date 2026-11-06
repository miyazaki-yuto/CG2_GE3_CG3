#pragma once
#include "CommonTypes.h"
#include <map>
#include <string>
#include <vector>
class Model;
class AssetManager;
struct aiScene;
namespace Assimp {
class Importer;
}

struct ModelImportClip {
  std::string id, name, sourceGuid, sourceTake;
  float start = 0, end = -1;
  bool loop = true;
  std::vector<std::string> aliases;
};
struct ModelImportSettings {
  bool automaticUnits = true, animations = true, preservePivots = true;
  float scale = 1, yawDegrees = 0, fallbackTicksPerSecond = 25, displayFps = 30;
  std::map<std::string, std::string> textures;
  std::vector<ModelImportClip> clips;
  bool Validate(std::string &error) const;
  std::string ToJson() const;
  static bool Parse(const std::string &, ModelImportSettings &, std::string &);
};
struct ModelImportReport {
  uint32_t vertices = 0, indices = 0, meshes = 0, bones = 0;
  struct Clip {
    std::string id, name;
    float seconds = 0;
  };
  std::vector<Clip> clips;
  std::vector<std::string> warnings;
};
class ModelImportService {
public:
  struct Texture {
    std::string key, path, original;
    bool embedded = false;
  };
  struct Preview {
    bool valid = false;
    std::string guid, path, sourceRevision, metaRevision, settingsJson;
    std::map<std::string, std::string> dependencies;
    ModelImportSettings settings;
    ModelImportReport report;
    std::vector<std::string> changes;
  };
  static bool FbxAvailable();
  static bool LoadSettings(const std::string &, ModelImportSettings &,
                           std::string &);
  static bool Metadata(const std::string &, const ModelImportSettings &,
                       std::string &, std::string &);
  static bool Inspect(const std::string &, const ModelImportSettings &,
                      ModelImportReport &, std::string &);
  static bool Textures(const std::string &, const ModelImportSettings &,
                       std::vector<Texture> &, std::string &);
  static bool ListTakes(const std::string &, const ModelImportSettings &,
                        std::vector<ModelImportReport::Clip> &, std::string &);
  static bool PreviewEdit(AssetManager &, const std::string &,
                          const ModelImportSettings &, Preview &,
                          std::string &);
  static bool Apply(AssetManager &, const Preview &, std::string &);
  static unsigned Configure(Assimp::Importer &, const std::string &,
                            const ModelImportSettings &);
  static bool Finish(Model &, const aiScene &, const ModelImportSettings &,
                     const std::string &, std::string &);
  static std::string TextureKey(const std::string &material, int type);
  static std::string ResolveTexture(const std::string &model,
                                    const std::string &imported,
                                    const std::string &key,
                                    const ModelImportSettings &);
};
