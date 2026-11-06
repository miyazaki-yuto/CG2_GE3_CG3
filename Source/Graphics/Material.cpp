#include "Material.h"
#include "DirectXCommon.h"
#include "TextureManager.h"
#include "AssetManager.h"
#include "Source/Rendering/RenderDevice.h"

#include <cstring>
#include <algorithm>
#include <utility>

Material::Material(
    ShaderManager* shaderManager,
    std::string shaderName)
    : shaderManager_(shaderManager) {
    SetShader(std::move(shaderName));
}

bool Material::SetShader(std::string shaderName) {
    if (shaderManager_ == nullptr ||
        shaderManager_->GetMaterialPipelineState(shaderName) == nullptr) {
        return false;
    }
    if (shaderName_ != shaderName) {
        authored_ = {};
        inherited_ = {};
        runtime_ = {};
        asset_.reset();
    }
    shaderName_ = std::move(shaderName);
    valuesDirty_ = true;
    synchronizedGeneration_ = 0;
    metadataGeneration_ = 0;
    metadataCache_ = {};
    SynchronizeDefinition();
    return true;
}

bool Material::SetFloat(const std::string& name, float value) {
    return SetFloatValues(
        name, ShaderParameterType::Float, value, 0.0f, 0.0f, 0.0f);
}

bool Material::SetFloat2(const std::string& name, float x, float y) {
    return SetFloatValues(
        name, ShaderParameterType::Float2, x, y, 0.0f, 0.0f);
}

bool Material::SetFloat3(
    const std::string& name, float x, float y, float z) {
    return SetFloatValues(
        name, ShaderParameterType::Float3, x, y, z, 0.0f);
}

bool Material::SetFloat4(
    const std::string& name, float x, float y, float z, float w) {
    return SetFloatValues(
        name, ShaderParameterType::Float4, x, y, z, w);
}

bool Material::SetFloatValues(
    const std::string& name,
    ShaderParameterType expectedType,
    float x,
    float y,
    float z,
    float w) {
    ShaderParameterValue value;
    value.type = expectedType;
    value.floats = {x, y, z, w};
    std::string error;
    return SetParameter(name, value, error);
}

bool Material::SetInt(const std::string& name, int32_t value) {
    ShaderParameterValue v;
    v.type = ShaderParameterType::Int;
    v.integer = value;
    std::string error;
    return SetParameter(name, v, error);
}

bool Material::SetBool(const std::string& name, bool value) {
    ShaderParameterValue v;
    v.type = ShaderParameterType::Bool;
    v.integer = value ? 1 : 0;
    std::string error;
    return SetParameter(name, v, error);
}

const ShaderParameterValue* Material::GetParameter(
    const std::string& name) const {
    const_cast<Material*>(this)->SynchronizeDefinition();
    const auto parameter = parameters_.find(name);
    return parameter != parameters_.end() ? &parameter->second : nullptr;
}

std::vector<ShaderParameterDefinition>
Material::GetParameterDefinitions() const {
    const_cast<Material*>(this)->SynchronizeAsset();
    return shaderManager_ != nullptr
        ? shaderManager_->GetParameterDefinitions(shaderName_)
        : std::vector<ShaderParameterDefinition>{};
}

ID3D12PipelineState* Material::GetPipelineState() {
    SynchronizeDefinition();
    return shaderManager_ != nullptr
        ? shaderManager_->GetMaterialPipelineState(shaderName_)
        : nullptr;
}

void Material::WriteParameterBuffer(
    void* destination,
    size_t destinationSize) {
    if (destination == nullptr || destinationSize == 0) {
        return;
    }
    std::memset(destination, 0, destinationSize);
    SynchronizeDefinition();

    for (const ShaderParameterDefinition& definition :
        GetParameterDefinitions()) {
        const auto value = parameters_.find(definition.name);
        if (value == parameters_.end() ||
            definition.offset >= destinationSize) {
            continue;
        }

        std::byte* target =
            static_cast<std::byte*>(destination) + definition.offset;
        const size_t remainingSize = destinationSize - definition.offset;
        if (definition.type == ShaderParameterType::Int ||
            definition.type == ShaderParameterType::Bool) {
            if (remainingSize >= sizeof(int32_t)) {
                std::memcpy(
                    target, &value->second.integer, sizeof(int32_t));
            }
            continue;
        }

        size_t componentCount = 1;
        if (definition.type == ShaderParameterType::Float2) {
            componentCount = 2;
        } else if (definition.type == ShaderParameterType::Float3) {
            componentCount = 3;
        } else if (definition.type == ShaderParameterType::Float4) {
            componentCount = 4;
        }
        const size_t byteCount = sizeof(float) * componentCount;
        if (remainingSize >= byteCount) {
            std::memcpy(
                target, value->second.floats.data(), byteCount);
        }
    }
}

void Material::SynchronizeAsset() {
    if (asset_ && asset_->generation != assetGeneration_) {
        assetGeneration_ = asset_->generation;
        if (!asset_->shaderName.empty() && asset_->shaderName != shaderName_) {
            shaderName_ = asset_->shaderName;
            synchronizedGeneration_ = metadataGeneration_ = 0;
        }
        valuesDirty_ = true;
    }
}
void Material::SynchronizeDefinition() {
    SynchronizeAsset();
    if (!shaderManager_ || shaderName_.empty()) {
        if (asset_ && !asset_->error.empty())
            unapplied_ = {asset_->error};
        return;
    }
    const auto generation = shaderManager_->GetShaderGeneration(shaderName_);
    if (!generation || (generation == synchronizedGeneration_ && !valuesDirty_))
        return;
    // Migrate legacy names to stable IDs once; all newly authored entries already use IDs.
    const auto definitions = GetParameterDefinitions();
    for (auto* layer : {&inherited_, &authored_, &runtime_})
        for (const auto& p : definitions) {
            const auto id = p.id.empty() ? p.name : p.id;
            if (id != p.name) {
                auto it = layer->parameters.find(p.name);
                if (it == layer->parameters.end())
                    for (const auto& alias : p.aliases) {
                        it = layer->parameters.find(alias);
                        if (it != layer->parameters.end())
                            break;
                    }
                if (it != layer->parameters.end() && !layer->parameters.contains(id)) {
                    layer->parameters[id] = it->second;
                    layer->parameters.erase(it);
                }
            }
        }
    parameters_.clear();
    parameterNamesById_.clear();
    parameterIdsByName_.clear();
    textures_.clear();
    unapplied_.clear();
    for (const auto& p : definitions) {
        parameters_[p.name] = p.defaultValue;
        parameterNamesById_[p.id.empty() ? p.name : p.id] = p.name;
        parameterIdsByName_[p.name] = p.id.empty() ? p.name : p.id;
    }
    const auto overlay = [&](const MaterialValues& values) {
        for (const auto& [id, p] : values.parameters) {
            auto name = parameterNamesById_.find(id);
            if (name == parameterNamesById_.end() ||
                parameters_.at(name->second).type != p.value.type) {
                unapplied_.push_back(id + ": 項目がないか型が変わっています。");
                continue;
            }
            parameters_[name->second] = p.value;
        }
        for (const auto& [id, t] : values.textures) {
            auto defs = TextureDefinitions();
            auto p = std::find_if(defs.begin(), defs.end(),
                                  [&](const auto& p) { return p.id == id || p.name == id; });
            if (p == defs.end()) {
                unapplied_.push_back(id + ": 画像項目がありません。");
                continue;
            }
            textures_[p->id] = {t.guid, t.srgb};
        }
    };
    if (asset_) {
        if (!asset_->error.empty())
            unapplied_.push_back(asset_->error);
        overlay(asset_->data.values);
    }
    overlay(inherited_);
    overlay(authored_);
    overlay(runtime_);
    synchronizedGeneration_ = generation;
    valuesDirty_ = false;
}
const ShaderMaterialMetadata& Material::Metadata() const {
    const_cast<Material*>(this)->SynchronizeAsset();
    const auto generation = shaderManager_ ? shaderManager_->GetShaderGeneration(shaderName_) : 0;
    if (generation != metadataGeneration_) {
        metadataCache_ = shaderManager_ ? shaderManager_->GetMaterialMetadata(shaderName_)
                                        : ShaderMaterialMetadata{};
        metadataGeneration_ = generation;
    }
    return metadataCache_;
}
std::vector<ShaderTextureDefinition> Material::TextureDefinitions() const {
    return Metadata().textures;
}
ID3D12PipelineState* Material::ShadowPipeline() const {
    const_cast<Material*>(this)->SynchronizeAsset();
    return shaderManager_ ? shaderManager_->GetShadowPipelineState(shaderName_) : nullptr;
}
bool Material::SetTexture(const std::string& id, const std::string& guid, bool srgb) {
    std::string error;
    return SetImage(id, guid, srgb, error);
}
void Material::BindGraph(DirectXCommon* dx, TextureManager* textures, int fallback) {
    float frame[12]{dx->shaderTime,
                    dx->shaderDelta,
                    0,
                    0,
                    dx->shaderCamera[0],
                    dx->shaderCamera[1],
                    dx->shaderCamera[2],
                    1,
                    dx->shaderViewSize[0],
                    dx->shaderViewSize[1],
                    dx->shaderViewSize[2],
                    dx->shaderViewSize[3]};
    dx->GetCommandList()->SetGraphicsRoot32BitConstants(12, 12, frame, 0);
    const auto& metadata = Metadata();
    if (!metadata.graph)
        return;
    const auto& bindings = Rendering::CurrentDrawPipelines();
    const auto fallbackView = textures->GetSrvHandleGPU(fallback);
    dx->GetCommandList()->SetGraphicsRootDescriptorTable(
        14, bindings.sceneColor.ptr ? bindings.sceneColor : fallbackView);
    dx->GetCommandList()->SetGraphicsRootDescriptorTable(
        15, bindings.sceneDepth.ptr ? bindings.sceneDepth : fallbackView);
    std::array<int, 8> handles;
    handles.fill(fallback);
    error_.clear();
    auto* assets = shaderManager_->Assets();
    for (const auto& def : metadata.textures) {
        auto guid = def.guid;
        bool srgb = def.srgb;
        if (auto it = textures_.find(def.id); it != textures_.end()) {
            guid = it->second.guid;
            srgb = it->second.srgb;
        }
        if (guid.empty())
            continue;
        std::string error;
        int handle = assets ? (srgb ? assets->LoadTexture(guid, &error)
                                    : assets->LoadLinearTexture(guid, &error))
                            : -1;
        if (handle >= 0 && def.slot < 8)
            handles[def.slot] = handle;
        else {
            error_ = "画像を解決できません（既定画像を使用）: " + guid + " " + error;
            if (assets && !def.guid.empty() && guid != def.guid && def.slot < 8) {
                std::string ignored;
                const int inheritedHandle = def.srgb
                                                ? assets->LoadTexture(def.guid, &ignored)
                                                : assets->LoadLinearTexture(def.guid, &ignored);
                if (inheritedHandle >= 0)
                    handles[def.slot] = inheritedHandle;
            }
        }
    }
    dx->GetCommandList()->SetGraphicsRootDescriptorTable(13, textures->GraphTextureTable(handles));
}
