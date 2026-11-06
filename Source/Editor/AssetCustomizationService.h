#pragma once
#include "AssetFileOperations.h"
#include "VisualScriptComponent.h"
class GameObject;
class SceneSerializer;
class PrefabManager;

// The editor, C++ tools and AI share the same value-owned preview/commit protocol.
class AssetCustomizationService {
  public:
    struct Options {
        std::string name, folder;
        bool hierarchy = true, switchInstance = true;
        uint64_t scriptObject = 0;
    };
    struct Script {
        uint64_t object = 0;
        std::string path, guid;
        VisualScriptComponent::AuthoringState state;
    };
    struct Plan {
        bool valid = false;
        uint64_t root = 0;
        Options options;
        std::string revision, prefabGuid;
        AssetFileOperations::Plan files;
        std::vector<Script> scripts;
        std::vector<std::string> warnings;
        std::map<uint64_t, std::string> objectIds;
        std::map<std::pair<uint64_t, std::string>, std::string> componentIds;
        std::map<std::string, std::string> sources;
    };
    static bool Begin(VisualScriptComponent &, std::string &error);
    static std::vector<VisualScriptAuthoring::Change> Differences(const VisualScriptComponent &);
    static bool Reset(VisualScriptComponent &, std::string &error);
    static std::string Origin(const VisualScriptComponent &);
    static bool Preview(GameObject &, AssetManager &, SceneSerializer &, const Options &, Plan &,
                        std::string &);
    static bool Commit(GameObject &, AssetManager &, SceneSerializer &, PrefabManager *, Plan &,
                       std::string &);
    // Publish a numeric setting, mapping it to a purpose parameter or a graph variable/input.
    static bool Publish(VisualScriptGraph &, const std::string &graph, int node,
                        const std::string &field, const std::string &displayName,
                        std::string &error, const VisualScriptVariableMetadata &metadata = {});
};
