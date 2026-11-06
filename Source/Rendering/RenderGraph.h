#pragma once
#include <d3d12.h>
#include <wrl.h>
#include <functional>
#include <string>
#include <vector>
#include <cstdint>
namespace Rendering {
using ResourceId = uint32_t;
constexpr ResourceId InvalidResource = ~0u;
enum class Stage : int {
    Shadows = 0,
    BeforeOpaque = 100,
    Opaque = 200,
    AfterOpaque = 300,
    BeforeTransparent = 340,
    Transparent = 350,
    BeforeToneMapping = 400,
    ToneMapping = 500,
    BeforeUI = 600,
    UI = 700,
    AfterUI = 800,
    Present = 900
};
enum class Access {
    Read,
    Write,
    ReadWrite
};
struct ResourceUse {
    ResourceId resource = InvalidResource;
    D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON;
    Access access = Access::Read;
};
struct PassStatistics {
    std::string name;
    double cpuMilliseconds = 0, gpuMilliseconds = -1;
};
class RenderGraph {
  public:
    struct Resource {
        std::string name;
        Microsoft::WRL::ComPtr<ID3D12Resource> native;
        D3D12_RESOURCE_STATES initial = D3D12_RESOURCE_STATE_COMMON,
                              final = D3D12_RESOURCE_STATE_COMMON;
        bool initialized = false;
    };
    struct Pass {
        std::string name;
        Stage stage = Stage::AfterOpaque;
        std::vector<ResourceUse> resources;
        std::function<void(ID3D12GraphicsCommandList*)> execute;
        std::vector<std::string> after;
    };
    ResourceId Import(Resource resource);
    ResourceId Token(const std::string& name, bool initialized = false);
    void AddPass(Pass pass);
    bool Compile(std::string& error);
    bool Execute(ID3D12GraphicsCommandList* commands, std::string& error,
                 ID3D12QueryHeap* queries = nullptr, ID3D12Resource* timingReadback = nullptr);
    const std::vector<Resource>& Resources() const {
        return resources_;
    }
    const std::vector<Pass>& Passes() const {
        return passes_;
    }
    const std::vector<uint32_t>& Order() const {
        return order_;
    }
    const std::vector<PassStatistics>& Statistics() const {
        return statistics_;
    }

  private:
    std::vector<Resource> resources_;
    std::vector<Pass> passes_;
    std::vector<uint32_t> order_;
    std::vector<PassStatistics> statistics_;
    bool compiled_ = false;
};
} // namespace Rendering
