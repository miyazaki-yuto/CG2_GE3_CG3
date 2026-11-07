#pragma once
#include "RenderGraph.h"
#include "BlendMode.h"
#include <array>
#include <dxcapi.h>
#include <map>
#include <memory>
#include <ostream>
#include <filesystem>
#include <chrono>
class DirectXCommon;
class ShaderManager;
namespace Rendering {
struct DrawPipelineBindings {
    std::array<ID3D12PipelineState*, kBlendModeCount> objects{};
    // Set only in the opaque pass. Null elsewhere, so Scene falls back to single draws.
    std::array<ID3D12PipelineState*, kBlendModeCount> instancedObjects{};
    D3D12_GPU_DESCRIPTOR_HANDLE sceneColor{}, sceneDepth{};
    ID3D12RootSignature* shadowRoot = nullptr;
    ID3D12PipelineState* shadow = nullptr;
};
const DrawPipelineBindings& CurrentDrawPipelines();
class ScopedDrawPipelines {
  public:
    explicit ScopedDrawPipelines(DrawPipelineBindings bindings);
    ~ScopedDrawPipelines();
    ScopedDrawPipelines(const ScopedDrawPipelines&) = delete;

  private:
    DrawPipelineBindings previous_;
};
struct RenderCapabilities {
    D3D12_RAYTRACING_TIER rayTracing = D3D12_RAYTRACING_TIER_NOT_SUPPORTED;
    D3D_SHADER_MODEL shaderModel = D3D_SHADER_MODEL_6_0;
    bool timestamps = false;
};
class ShaderCompiler {
  public:
    struct Program {
        Microsoft::WRL::ComPtr<IDxcBlob> code;
        uint64_t generation = 0;
        std::string error;
    };
    void Initialize(ShaderManager* manager) {
        manager_ = manager;
    }
    Program Load(const std::string& path, const std::wstring& profile,
                 const std::wstring& entry = L"main");
    const std::map<std::string, Program>& Diagnostics() const {
        return diagnostics_;
    }

  private:
    struct Record {
        Program program;
        std::string stamp;
        std::chrono::steady_clock::time_point nextCheck{};
    };
    ShaderManager* manager_ = nullptr;
    std::map<std::string, Record> records_;
    std::map<std::string, Program> diagnostics_;
};
struct RenderTextureDesc {
    uint32_t width = 1, height = 1, layers = 1;
    DXGI_FORMAT format = DXGI_FORMAT_R16G16B16A16_FLOAT, srv = DXGI_FORMAT_R16G16B16A16_FLOAT;
    DXGI_FORMAT rtv = DXGI_FORMAT_UNKNOWN, dsv = DXGI_FORMAT_UNKNOWN;
    D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE;
    bool operator==(const RenderTextureDesc&) const = default;
};
struct RenderTexture {
    std::string name;
    RenderTextureDesc desc;
    Microsoft::WRL::ComPtr<ID3D12Resource> native;
    D3D12_CPU_DESCRIPTOR_HANDLE srvCPU{}, uavCPU{};
    D3D12_GPU_DESCRIPTOR_HANDLE srvGPU{}, uavGPU{};
    std::vector<D3D12_CPU_DESCRIPTOR_HANDLE> depthViews;
    D3D12_CPU_DESCRIPTOR_HANDLE renderTarget{};
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    uint64_t bytes = 0;
};
class RenderResourceManager {
  public:
    void Initialize(DirectXCommon* dx);
    std::shared_ptr<RenderTexture> Texture(const std::string& name, const RenderTextureDesc& desc);
    std::shared_ptr<RenderTexture> ExternalTexture(const std::string& name, ID3D12Resource* native,
                                                   DXGI_FORMAT srv, D3D12_RESOURCE_STATES state);
    Microsoft::WRL::ComPtr<ID3D12Resource> Buffer(uint64_t bytes, D3D12_RESOURCE_FLAGS flags,
                                                  D3D12_RESOURCE_STATES state,
                                                  D3D12_HEAP_TYPE heap = D3D12_HEAP_TYPE_DEFAULT);
    void Retire(Microsoft::WRL::ComPtr<IUnknown> object);
    void Collect();
    void Bind(ID3D12GraphicsCommandList* commands) const;
    ID3D12DescriptorHeap* Heap() const {
        return heap_.Get();
    }
    const std::map<std::string, std::shared_ptr<RenderTexture>>& Textures() const {
        return textures_;
    }
    uint64_t Bytes() const;
    uint64_t Budget() const {
        return budget_;
    }
    void SetBudget(uint64_t bytes) {
        budget_ = bytes;
    }

  private:
    std::shared_ptr<RenderTexture> Make(const std::string& name, const RenderTextureDesc& desc,
                                        ID3D12Resource* imported = nullptr);
    void Release(const std::shared_ptr<RenderTexture>& texture);
    uint32_t Allocate();
    DirectXCommon* dx_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> heap_, cpuHeap_, dsvHeap_, rtvHeap_;
    UINT descriptorSize_ = 0, dsvSize_ = 0, rtvSize_ = 0;
    uint32_t next_ = 0;
    std::vector<uint32_t> free_;
    uint64_t budget_ = 512ull * 1024 * 1024;
    struct Retired {
        uint64_t fence = 0;
        Microsoft::WRL::ComPtr<IUnknown> object;
        std::vector<uint32_t> descriptors;
    };
    std::vector<Retired> retired_;
    std::map<std::string, std::shared_ptr<RenderTexture>> textures_;
    std::map<const RenderTexture*, std::vector<uint32_t>> descriptorIds_;
};
class PipelineCache {
  public:
    void Initialize(DirectXCommon* dx, RenderResourceManager* resources) {
        dx_ = dx;
        resources_ = resources;
    }
    Microsoft::WRL::ComPtr<ID3D12RootSignature> RootSignature(
        const std::string& key, const D3D12_ROOT_SIGNATURE_DESC& desc);
    ID3D12PipelineState* Graphics(const std::string& key,
                                  const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc);
    ID3D12PipelineState* Compute(const std::string& key,
                                 const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc);
    size_t Count() const {
        return graphics_.size() + compute_.size();
    }

  private:
    struct State {
        uint64_t hash = 0;
        Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
    };
    struct Root {
        uint64_t hash = 0;
        Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
    };
    DirectXCommon* dx_ = nullptr;
    RenderResourceManager* resources_ = nullptr;
    std::map<std::string, Root> roots_;
    std::map<std::string, State> graphics_, compute_;
};
struct RenderDevice {
    DirectXCommon* dx = nullptr;
    ShaderManager* legacyShaders = nullptr;
    ShaderCompiler shaders;
    PipelineCache pipelines;
    RenderResourceManager resources;
    RenderCapabilities capabilities;
    void Initialize(DirectXCommon* dxCommon, ShaderManager* shaderManager);
};
} // namespace Rendering
