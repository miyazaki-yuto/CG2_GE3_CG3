#pragma once

#include "BlendMode.h"
#include "ShaderParameterPresentation.h"
#include <Windows.h>
#include <d3d12.h>
#include <dxcapi.h>
#include <wrl.h>

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

class AssetManager;

enum class ShaderParameterType {
    Float,
    Float2,
    Float3,
    Float4,
    Int,
    Bool
};

struct ShaderParameterValue {
    ShaderParameterType type = ShaderParameterType::Float;
    std::array<float, 4> floats{};
    int32_t integer = 0;
};

struct ShaderParameterDefinition {
    std::string name;
    ShaderParameterType type = ShaderParameterType::Float;
    uint32_t offset = 0;
    ShaderParameterValue defaultValue{};
    std::string id;
    bool color = false;
    std::string displayName;
    std::vector<std::string> aliases;
    ShaderParameterPresentation ui;
};

struct ShaderTextureDefinition {
    std::string id, name, guid;
    bool srgb = true;
    uint32_t slot = 0;
    ShaderParameterPresentation ui;
};
struct ShaderMaterialMetadata {
    std::vector<ShaderTextureDefinition> textures;
    bool vertexDeformed = false, graph = false, alphaClip = false, preview = false;
    int renderOrder = 0;
    bool sceneRead = false;
};

// C++ and JSON share this material ABI (standard mesh input and root signature).
// Paths in C++ are relative to the game's working directory. b3 is 256 bytes.
struct MaterialShaderDefinition {
    std::string name;
    std::filesystem::path vertexShaderPath = "Shaders/Object3d.VS.hlsl";
    std::filesystem::path pixelShaderPath, shadowPixelPath;
    std::wstring vertexProfile = L"vs_6_0", pixelProfile = L"ps_6_0";
    std::wstring vertexEntry = L"main", pixelEntry = L"main";
    BlendMode blendMode = BlendMode::None;
    std::string cull = "Back";
    bool depthWrite = true, depthTest = true;
    std::vector<ShaderParameterDefinition> parameters;
    ShaderMaterialMetadata metadata;
    MaterialShaderDefinition() {
        metadata.graph = true;
    }
};

// DXC、JSONシェーダー定義、PSO、ホットリロードを一元管理する。
class ShaderManager {
public:
    static constexpr uint32_t kMaterialParameterBufferSize = 256;

    ShaderManager() = default;
    ~ShaderManager() = default;

    ShaderManager(const ShaderManager&) = delete;
    ShaderManager& operator=(const ShaderManager&) = delete;

    void Initialize(std::ostream& logStream);
    std::filesystem::path MaterialDefinitionPath(const std::string& name) const;

    // While recording, each compiled shader is also written to Shaders/Cache. A shipped game
    // reads that folder first, so it starts faster and can run without the compiler DLLs.
    static void SetCacheRecording(bool enabled);

    Microsoft::WRL::ComPtr<IDxcBlob> LoadShader(
        const std::wstring& filePath,
        const std::wstring& profile,
        std::ostream& logStream,
        const std::wstring& entryPoint = L"main");
    Microsoft::WRL::ComPtr<IDxcBlob> ReloadShader(
        const std::wstring& filePath,
        const std::wstring& profile,
        std::ostream& logStream,
        const std::wstring& entryPoint = L"main");

    // Graphicsが作成した標準Object3D PSOをテンプレートとして保存する。
    // JSONから追加するシェーダーは頂点形式とRoot Signatureを共有する。
    void SetMaterialPipelineTemplate(
        ID3D12Device* device,
        ID3D12RootSignature* rootSignature,
        const D3D12_GRAPHICS_PIPELINE_STATE_DESC& pipelineTemplate);

    bool LoadShaderDefinition(
        const std::filesystem::path& jsonPath,
        std::ostream& logStream,
        bool forceReload = false);
    size_t LoadShaderDefinitions(const std::filesystem::path& directory, std::ostream& logStream,
                                 bool watchNewFiles = true);
    void WatchDirectory(const std::filesystem::path& directory);

    // Atomic registration: invalid definitions/compiles preserve the last valid PSO.
    // Names owned by a JSON asset cannot be replaced by code, or vice versa.
    static bool ValidateMaterialShader(const MaterialShaderDefinition& definition,
                                       std::string& error);
    bool RegisterMaterialShader(const MaterialShaderDefinition& definition, std::ostream& logStream,
                                bool replaceExisting = false);
    size_t LoadRegisteredMaterialShaders(std::ostream& logStream);
    const std::vector<std::string>& CodeRegistrationErrors() const {
        return codeRegistrationErrors_;
    }

    // 500ms間隔でJSON、HLSL、直接・間接includeファイルを確認する。
    void UpdateHotReload(std::ostream& logStream);

    D3D12_GRAPHICS_PIPELINE_STATE_DESC GetMaterialPipelineTemplate() const {
        std::lock_guard<std::mutex> lock(mutex_);
        return materialPipelineTemplate_;
    }
    ID3D12PipelineState* GetMaterialPipelineState(
        const std::string& shaderName) const;
    std::vector<ShaderParameterDefinition> GetParameterDefinitions(
        const std::string& shaderName) const;
    std::vector<std::string> GetShaderNames() const;
    uint64_t GetShaderGeneration(const std::string& shaderName) const;
    const std::string& GetLastError() const { return lastError_; }

    void SetAssets(AssetManager* assets) {
        assets_ = assets;
    }
    AssetManager* Assets() const {
        return assets_;
    }
    ShaderMaterialMetadata GetMaterialMetadata(const std::string& name) const;
    ID3D12PipelineState* GetShadowPipelineState(const std::string& name) const;
    void ReleaseRetiredStates(uint64_t submitted, uint64_t completed);
    void ClearCache();
    size_t GetCachedShaderCount() const;
    bool IsInitialized() const;

private:
    struct ShaderKey {
        std::wstring filePath;
        std::wstring profile;
        std::wstring entryPoint;

        bool operator==(const ShaderKey& other) const {
            return filePath == other.filePath &&
                profile == other.profile &&
                entryPoint == other.entryPoint;
        }
    };

    struct ShaderKeyHash {
        size_t operator()(const ShaderKey& key) const;
    };

    struct DependencyStamp {
        std::filesystem::path path;
        std::filesystem::file_time_type writeTime{};
    };

    struct MaterialShaderRecord {
        std::string name;
        std::filesystem::path jsonPath;
        std::filesystem::path vertexShaderPath;
        std::filesystem::path pixelShaderPath;
        std::wstring vertexProfile = L"vs_6_0";
        std::wstring pixelProfile = L"ps_6_0";
        std::wstring vertexEntry = L"main";
        std::wstring pixelEntry = L"main";
        std::vector<ShaderParameterDefinition> parameters;
        std::vector<DependencyStamp> dependencies;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> pipelineState;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> shadowPipeline;
        ShaderMaterialMetadata metadata;
        MaterialShaderDefinition codeDefinition;
        uint64_t generation = 1;
    };

    Microsoft::WRL::ComPtr<IDxcBlob> LoadShaderInternal(
        const std::wstring& filePath,
        const std::wstring& profile,
        std::ostream& logStream,
        const std::wstring& entryPoint,
        bool forceReload);
    static std::filesystem::path CachePath(const ShaderKey& key);
    Microsoft::WRL::ComPtr<IDxcBlob> CompileShader(
        const ShaderKey& key,
        std::ostream& logStream);

    bool BuildMaterialPipeline(MaterialShaderDefinition definition,
                               const std::filesystem::path& jsonPath, std::ostream& logStream,
                               bool forceReload, bool replaceExisting);
    std::vector<std::string> codeRegistrationErrors_;
    AssetManager* assets_ = nullptr;
    mutable std::mutex mutex_;
    Microsoft::WRL::ComPtr<IDxcUtils> dxcUtils_;
    Microsoft::WRL::ComPtr<IDxcCompiler3> dxcCompiler_;
    Microsoft::WRL::ComPtr<IDxcIncludeHandler> includeHandler_;
    std::unordered_map<
        ShaderKey,
        Microsoft::WRL::ComPtr<IDxcBlob>,
        ShaderKeyHash> shaderCache_;

    Microsoft::WRL::ComPtr<ID3D12Device> device_;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> materialRootSignature_;
    D3D12_GRAPHICS_PIPELINE_STATE_DESC materialPipelineTemplate_{};
    std::vector<D3D12_INPUT_ELEMENT_DESC> materialInputElements_;
    std::unordered_map<std::string, MaterialShaderRecord> materialShaders_;
    std::vector<std::filesystem::path> definitionDirectories_;
    // GPUが旧PSOを参照中でも解放されないよう、置換後も寿命を保持する。
    struct RetiredState {
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
        uint64_t fence = 0;
    };
    std::vector<RetiredState> retiredPipelineStates_;
    std::chrono::steady_clock::time_point lastHotReloadCheck_{};
    std::string lastError_;
};
