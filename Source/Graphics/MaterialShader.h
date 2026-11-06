#pragma once
#include "ShaderManager.h"
#include <utility>

namespace EngineAPI {
// Each numeric declaration reserves one 16-byte HLSL cbuffer register, c0..c15.
// Build() owns its result; no pointers to a temporary builder are retained.
class MaterialShaderBuilder {
  public:
    explicit MaterialShaderBuilder(std::string name) {
        definition_.name = std::move(name);
    }
    MaterialShaderBuilder& Pixel(std::filesystem::path path, std::wstring entry = L"main") {
        definition_.pixelShaderPath = std::move(path);
        definition_.pixelEntry = std::move(entry);
        return *this;
    }
    MaterialShaderBuilder& Vertex(std::filesystem::path path, std::wstring entry = L"main") {
        definition_.vertexShaderPath = std::move(path);
        definition_.vertexEntry = std::move(entry);
        return *this;
    }
    MaterialShaderBuilder& Shadow(std::filesystem::path path) {
        definition_.shadowPixelPath = std::move(path);
        return *this;
    }
    MaterialShaderBuilder& Float(std::string name, float value, std::string id = {}) {
        return Parameter(std::move(name), ShaderParameterType::Float, {value, 0, 0, 0}, 0,
                         std::move(id));
    }
    MaterialShaderBuilder& Float2(std::string name, float x, float y, std::string id = {}) {
        return Parameter(std::move(name), ShaderParameterType::Float2, {x, y, 0, 0}, 0,
                         std::move(id));
    }
    MaterialShaderBuilder& Float3(std::string name, float x, float y, float z,
                                  std::string id = {}) {
        return Parameter(std::move(name), ShaderParameterType::Float3, {x, y, z, 0}, 0,
                         std::move(id));
    }
    MaterialShaderBuilder& Float4(std::string name, float x, float y, float z, float w,
                                  std::string id = {}) {
        return Parameter(std::move(name), ShaderParameterType::Float4, {x, y, z, w}, 0,
                         std::move(id));
    }
    MaterialShaderBuilder& Color(std::string name, float r, float g, float b, float a = 1,
                                 std::string id = {}) {
        Float4(std::move(name), r, g, b, a, std::move(id));
        definition_.parameters.back().color = true;
        return *this;
    }
    MaterialShaderBuilder& Int(std::string name, int32_t value, std::string id = {}) {
        return Parameter(std::move(name), ShaderParameterType::Int, {}, value, std::move(id));
    }
    MaterialShaderBuilder& Bool(std::string name, bool value, std::string id = {}) {
        return Parameter(std::move(name), ShaderParameterType::Bool, {}, value ? 1 : 0,
                         std::move(id));
    }
    // Fixed ID is optional; name is used by default. Empty GUID uses the model's texture.
    MaterialShaderBuilder& Texture(std::string name, std::string guid = {}, bool srgb = true,
                                   std::string id = {}) {
        auto& textures = definition_.metadata.textures;
        const auto slot = static_cast<uint32_t>(textures.size());
        if (id.empty())
            id = name;
        textures.push_back({std::move(id), std::move(name), std::move(guid), srgb, slot});
        return *this;
    }
    MaterialShaderBuilder& Blend(BlendMode mode) {
        definition_.blendMode = mode;
        definition_.metadata.renderOrder = mode == BlendMode::None ? 0 : 100;
        definition_.depthWrite = mode == BlendMode::None;
        return *this;
    }
    MaterialShaderBuilder& SceneRead(bool value = true) {
        definition_.metadata.sceneRead = value;
        return *this;
    }
    MaterialShaderBuilder& TwoSided(bool value = true) {
        definition_.cull = value ? "None" : "Back";
        return *this;
    }
    MaterialShaderBuilder& Depth(bool test, bool write) {
        definition_.depthTest = test;
        definition_.depthWrite = write;
        return *this;
    }
    MaterialShaderBuilder& Deformed(bool value = true) {
        definition_.metadata.vertexDeformed = value;
        return *this;
    }
    MaterialShaderBuilder& AlphaClip(bool value = true) {
        definition_.metadata.alphaClip = value;
        return *this;
    }
    MaterialShaderDefinition Build() const {
        return definition_;
    }

  private:
    MaterialShaderBuilder& Parameter(std::string name, ShaderParameterType type,
                                     std::array<float, 4> value, int32_t integer, std::string id) {
        ShaderParameterDefinition parameter;
        parameter.name = std::move(name);
        parameter.type = type;
        parameter.offset = static_cast<uint32_t>(definition_.parameters.size()) * 16;
        parameter.defaultValue = {type, value, integer};
        parameter.id = id.empty() ? parameter.name : std::move(id);
        definition_.parameters.push_back(std::move(parameter));
        return *this;
    }
    MaterialShaderDefinition definition_;
};
} // namespace EngineAPI

using MaterialShaderFactory = MaterialShaderDefinition (*)();
// Factories run after the renderer is ready, never during static initialization.
bool RegisterMaterialShaderFactory(MaterialShaderFactory factory);
#define CG2_MATERIAL_JOIN_IMPL(a, b) a##b
#define CG2_MATERIAL_JOIN(a, b) CG2_MATERIAL_JOIN_IMPL(a, b)
#define CG2_MATERIAL_SHADER(Factory)                                                               \
    namespace {                                                                                    \
    [[maybe_unused]] const bool CG2_MATERIAL_JOIN(cg2Material_, __LINE__) =                        \
        ::RegisterMaterialShaderFactory(Factory);                                                  \
    }
