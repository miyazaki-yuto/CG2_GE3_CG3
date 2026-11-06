#pragma once
#include "VisualScriptJson.h"
#include <map>
#include <string>
#include <vector>
#include <cstdint>

class GameObject;
class SceneSerializer;

// Pure, value-owned prefab diff/merge protocol, shared by editor and C++/AI APIs.
class PrefabOverrideService {
  public:
    using Json = VisualScriptJson::JsonValue;
    struct Patch {
        std::string path, kind = "set", reason;
        Json value;
        bool placement = false, unapplied = false;
    };
    struct Change {
        std::string id, path, objectId, componentId, property, label, kind, reason;
        Json prefab, instance;
        bool placement = false, unapplied = false;
    };
    static void UpgradeMaterials(Json& model);
    static bool Normalize(const std::string &sceneJson, const std::string &guid, Json &model,
                          std::string &error);
    static bool Capture(GameObject &root, SceneSerializer &serializer, Json &model,
                        std::vector<std::string> &explicitValues, std::string &error);
    static bool ToScene(const Json &model, const std::map<std::string, uint64_t> &ids,
                        std::string &sceneJson, std::string &error, bool templateFile = false);
    static std::vector<Patch> Track(const Json &baseline, const std::vector<Patch> &previous,
                                    const Json &current,
                                    const std::vector<std::string> &explicitValues);
    static bool Merge(const Json &baseline, std::vector<Patch> &patches, Json &result,
                      std::string &error);
    static std::vector<Change> Describe(const Json &baseline, const std::vector<Patch> &patches);
    static std::string Serialize(const std::vector<Patch> &patches);
    static bool Deserialize(const std::string &json, std::vector<Patch> &patches,
                            std::string &error);
    static const Json *Find(const Json &model, const std::string &path);
    static bool Set(Json &model, const Patch &patch, std::string &error);
    static std::string Path(const std::vector<std::string> &parts);
    static std::vector<std::string> Parts(const std::string &path);
    static std::string Revision(const Json &model);
    static bool HasExternalReference(const Json &value);
};
