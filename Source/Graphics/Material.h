#pragma once

#include "ShaderManager.h"
#include "MaterialAsset.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class DirectXCommon;
class TextureManager;
struct MaterialTextureOverride {
    std::string guid;
    bool srgb = true;
};

// JSONシェーダー定義に対応する、GameObjectごとのMaterialインスタンス。
class Material {
public:
    Material(ShaderManager* shaderManager, std::string shaderName);

    bool SetShader(std::string shaderName);
    const std::string& GetShaderName() const {
        const_cast<Material*>(this)->SynchronizeAsset();
        return shaderName_;
    }

    bool SetFloat(const std::string& name, float value);
    bool SetFloat2(const std::string& name, float x, float y);
    bool SetFloat3(const std::string& name, float x, float y, float z);
    bool SetFloat4(
        const std::string& name, float x, float y, float z, float w);
    bool SetInt(const std::string& name, int32_t value);
    bool SetBool(const std::string& name, bool value);

    const ShaderParameterValue* GetParameter(const std::string& name) const;
    std::vector<ShaderParameterDefinition> GetParameterDefinitions() const;

    enum class Layer {
        Authored,
        Runtime
    };
    bool SetParameter(const std::string& id, const ShaderParameterValue& value, std::string& error,
                      Layer layer = Layer::Authored);
    const ShaderParameterValue* FindParameter(const std::string& id) const;
    std::string ParameterId(const std::string& name) const;
    bool SetImage(const std::string& id, const std::string& guid, bool srgb, std::string& error,
                  Layer layer = Layer::Authored);
    bool ResetParameter(const std::string& id, Layer layer = Layer::Authored);
    bool ResetImage(const std::string& id, Layer layer = Layer::Authored);
    void ResetRuntime();
    void BindAsset(std::shared_ptr<MaterialAssetSource> source);
    const std::string& AssetGuid() const;
    const MaterialValues& LocalOverrides() const {
        return authored_;
    }
    const MaterialValues& InheritedOverrides() const {
        return inherited_;
    }
    MaterialValues AuthoredValues() const;
    MaterialValues CaptureEffective() const;
    void SetInheritance(const MaterialValues& inherited, const MaterialValues& local);
    VisualScriptJson::JsonValue BindingJson() const;
    bool RestoreBinding(const VisualScriptJson::JsonValue& json, std::string& error);
    const std::vector<std::string>& Unapplied() const;
    std::shared_ptr<Material> RuntimeCopy() const;
    ID3D12PipelineState* GetPipelineState();
    void WriteParameterBuffer(void* destination, size_t destinationSize);

    bool SetTexture(const std::string& id, const std::string& guid, bool srgb);
    const std::unordered_map<std::string, MaterialTextureOverride>& TextureOverrides() const {
        return textures_;
    }
    std::vector<ShaderTextureDefinition> TextureDefinitions() const;
    const ShaderMaterialMetadata& Metadata() const;
    ID3D12PipelineState* ShadowPipeline() const;
    void BindGraph(DirectXCommon* dx, TextureManager* textures, int fallback);
    void ResetTexture(const std::string& id) {
        ResetImage(id);
    }
    const std::string& LastError() const {
        return error_;
    }

private:
  std::shared_ptr<MaterialAssetSource> asset_;
  MaterialValues inherited_, authored_, runtime_;
  uint64_t assetGeneration_ = 0;
  bool valuesDirty_ = true;
  std::vector<std::string> unapplied_;
  std::unordered_map<std::string, MaterialTextureOverride> textures_;
  std::unordered_map<std::string, std::string> parameterNamesById_, parameterIdsByName_;
  std::string error_;
  mutable ShaderMaterialMetadata metadataCache_;
  mutable uint64_t metadataGeneration_ = 0;
  bool SetFloatValues(const std::string& name, ShaderParameterType expectedType, float x, float y,
                      float z, float w);
  void SynchronizeAsset();
  void SynchronizeDefinition();

  ShaderManager* shaderManager_ = nullptr;
  std::string shaderName_;
  uint64_t synchronizedGeneration_ = 0;
  std::unordered_map<std::string, ShaderParameterValue> parameters_;
};
