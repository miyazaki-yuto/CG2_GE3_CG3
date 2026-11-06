#pragma once
#include "AssetManager.h"
#include "Vector3.h"
#include <cstdint>
#include <string>
class Scene;
class PrefabManager;
class EditorAssetActions {
  public:
    enum class Target {
        Create,
        Model,
        Texture,
        FallbackTexture,
        MaterialTexture,
        NormalTexture,
        ParticleTexture,
        Script,
        Font,
        MaterialAsset
    };
    struct Request {
        Target target = Target::Create;
        std::string guid, component;
        uint64_t object = 0, parent = 0;
        uint32_t material = 0;
        Vector3 position{};
        bool atWorldPosition = false;
        std::string slotName;
    };
    static AssetType RequiredType(Target target);
    static bool CanUse(AssetType type, Target target);
    static bool Execute(Scene& scene, AssetManager& assets, PrefabManager* prefabs,
                        const Request& request, int defaultTexture,
                        const std::string& defaultTextureGuid, uint64_t& created,
                        std::string& error);
};
