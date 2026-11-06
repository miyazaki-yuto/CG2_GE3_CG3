#pragma once
#include "ShaderManager.h"
#include "VisualScriptJson.h"
#include <map>
#include <memory>
struct MaterialParameterOverride {
    std::string name;
    ShaderParameterValue value;
};
struct MaterialTextureValue {
    std::string guid;
    bool srgb = true;
};
struct MaterialValues {
    std::map<std::string, MaterialParameterOverride> parameters;
    std::map<std::string, MaterialTextureValue> textures;
    bool Empty() const {
        return parameters.empty() && textures.empty();
    }
    void Overlay(const MaterialValues& other);
    VisualScriptJson::JsonValue ToJson() const;
    static bool Read(const VisualScriptJson::JsonValue& json, MaterialValues& out,
                     std::string& error);
};
struct MaterialAsset {
    std::string shaderGraphGuid, shaderName;
    MaterialValues values;
    std::string Serialize() const;
    static bool Read(const std::string& text, MaterialAsset& out, std::string& error);
};
// Instances share immutable authored data; only the editor service replaces this snapshot.
struct MaterialAssetSource {
    MaterialAsset data;
    std::string guid, shaderName, revision, error;
    uint64_t generation = 0;
};
