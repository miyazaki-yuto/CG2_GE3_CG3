#include "RenderDevice.h"
#include "DirectXCommon.h"
#include "ShaderManager.h"
#include "VisualScriptAuthoring.h"
#include <algorithm>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <cstring>
namespace Rendering {
namespace {
thread_local DrawPipelineBindings activeDrawPipelines;
}
const DrawPipelineBindings& CurrentDrawPipelines() {
    return activeDrawPipelines;
}
ScopedDrawPipelines::ScopedDrawPipelines(DrawPipelineBindings bindings)
    : previous_(activeDrawPipelines) {
    activeDrawPipelines = bindings;
}
ScopedDrawPipelines::~ScopedDrawPipelines() {
    activeDrawPipelines = previous_;
}
namespace {
void Require(HRESULT result, const char* text) {
    if (FAILED(result))
        throw std::runtime_error(std::string(text) + " (HRESULT " +
                                 std::to_string(static_cast<uint32_t>(result)) + ")");
}
uint64_t Hash(const void* data, size_t bytes, uint64_t h = 14695981039346656037ull) {
    auto* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < bytes; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}
std::filesystem::path Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
void Stamp(const std::filesystem::path& p, std::set<std::filesystem::path>& seen,
           std::string& stamp) {
    const auto full = std::filesystem::absolute(p).lexically_normal();
    if (!seen.insert(full).second)
        return;
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(full, ec);
    stamp += full.generic_string() + ":" +
             (ec ? "missing" : std::to_string(time.time_since_epoch().count())) + ";";
    std::ifstream file(full);
    std::string line;
    while (std::getline(file, line)) {
        const auto start = line.find("#include");
        if (start == std::string::npos)
            continue;
        const auto q = line.find('"', start + 8),
                   end = q == std::string::npos ? q : line.find('"', q + 1);
        if (q != std::string::npos && end != std::string::npos)
            Stamp(full.parent_path() / Path(line.substr(q + 1, end - q - 1)), seen, stamp);
    }
}
} // namespace
ShaderCompiler::Program ShaderCompiler::Load(const std::string& path, const std::wstring& profile,
                                             const std::wstring& entry) {
    if (!manager_)
        throw std::logic_error("Shader compiler is not initialized.");
    const auto ascii = [](const std::wstring& value) {
        std::string text;
        for (auto c : value)
            text.push_back(static_cast<char>(c));
        return text;
    };
    const auto key = path + ":" + ascii(profile) + ":" + ascii(entry);
    auto& record = records_[key];
    const auto now = std::chrono::steady_clock::now();
    if (now < record.nextCheck)
        return record.program;
    record.nextCheck = now + std::chrono::milliseconds(500);
    std::set<std::filesystem::path> dependencies;
    std::string stamp;
    Stamp(Path(path), dependencies, stamp);
    if (stamp != record.stamp) {
        record.stamp = stamp;
        std::ostringstream log;
        auto shader = manager_->ReloadShader(Path(path).wstring(), profile, log, entry);
        if (shader) {
            record.program.code = shader;
            ++record.program.generation;
            record.program.error.clear();
        } else
            record.program.error =
                log.str().empty() ? "Shader compilation failed: " + path : log.str();
    }
    diagnostics_[key] = record.program;
    return record.program;
}
void RenderResourceManager::Initialize(DirectXCommon* dx) {
    dx_ = dx;
    const auto create = [&](D3D12_DESCRIPTOR_HEAP_TYPE type, bool visible, auto& heap) {
        D3D12_DESCRIPTOR_HEAP_DESC d{};
        d.Type = type;
        d.NumDescriptors = 4096;
        d.Flags =
            visible ? D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE : D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        Require(dx_->GetDevice()->CreateDescriptorHeap(&d, IID_PPV_ARGS(&heap)),
                "Render descriptor heap creation failed");
    };
    create(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, true, heap_);
    create(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, false, cpuHeap_);
    create(D3D12_DESCRIPTOR_HEAP_TYPE_DSV, false, dsvHeap_);
    create(D3D12_DESCRIPTOR_HEAP_TYPE_RTV, false, rtvHeap_);
    descriptorSize_ =
        dx->GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    dsvSize_ = dx->GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
    rtvSize_ = dx->GetDevice()->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
}
uint32_t RenderResourceManager::Allocate() {
    if (!free_.empty()) {
        auto id = free_.back();
        free_.pop_back();
        return id;
    }
    if (next_ >= 4096)
        throw std::runtime_error("Render feature descriptor capacity (4096) exhausted.");
    return next_++;
}
uint64_t RenderResourceManager::Bytes() const {
    uint64_t total = 0;
    for (const auto& [name, t] : textures_) {
        (void)name;
        total += t->bytes;
    }
    return total;
}
void RenderResourceManager::Bind(ID3D12GraphicsCommandList* commands) const {
    ID3D12DescriptorHeap* heaps[]{heap_.Get()};
    commands->SetDescriptorHeaps(1, heaps);
}
Microsoft::WRL::ComPtr<ID3D12Resource> RenderResourceManager::Buffer(uint64_t bytes,
                                                                     D3D12_RESOURCE_FLAGS flags,
                                                                     D3D12_RESOURCE_STATES state,
                                                                     D3D12_HEAP_TYPE heap) {
    if (!bytes || bytes > budget_)
        throw std::runtime_error("Render buffer size exceeds budget.");
    D3D12_HEAP_PROPERTIES hp{};
    hp.Type = heap;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = (bytes + 255) & ~255ull;
    d.Height = d.DepthOrArraySize = d.MipLevels = 1;
    d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    d.Flags = flags;
    Microsoft::WRL::ComPtr<ID3D12Resource> result;
    Require(dx_->GetDevice()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr,
                                                      IID_PPV_ARGS(&result)),
            "Render buffer allocation failed");
    return result;
}
std::shared_ptr<RenderTexture> RenderResourceManager::Make(const std::string& name,
                                                           const RenderTextureDesc& desc,
                                                           ID3D12Resource* imported) {
    if (!desc.width || !desc.height || !desc.layers || desc.layers > 2048)
        throw std::invalid_argument("Invalid render texture extent.");
    auto texture = std::make_shared<RenderTexture>();
    texture->name = name;
    texture->desc = desc;
    D3D12_RESOURCE_DESC d{};
    d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    d.Width = desc.width;
    d.Height = desc.height;
    d.DepthOrArraySize = static_cast<UINT16>(desc.layers);
    d.MipLevels = 1;
    d.Format = desc.format;
    d.SampleDesc.Count = 1;
    d.Flags = desc.flags;
    if (imported)
        texture->native = imported;
    else {
        const auto info = dx_->GetDevice()->GetResourceAllocationInfo(0, 1, &d);
        if (info.SizeInBytes == ~0ull || info.SizeInBytes + Bytes() > budget_)
            throw std::runtime_error("Render texture budget exceeded.");
        D3D12_HEAP_PROPERTIES hp{};
        hp.Type = D3D12_HEAP_TYPE_DEFAULT;
        D3D12_CLEAR_VALUE clear{};
        clear.Format = desc.dsv != DXGI_FORMAT_UNKNOWN ? desc.dsv : desc.rtv;
        clear.DepthStencil.Depth = 1;
        const auto* cv = (desc.flags & D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL) ||
                                 (desc.flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)
                             ? &clear
                             : nullptr;
        Require(dx_->GetDevice()->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d,
                                                          D3D12_RESOURCE_STATE_COMMON, cv,
                                                          IID_PPV_ARGS(&texture->native)),
                "Render texture allocation failed");
        texture->bytes = info.SizeInBytes;
    }
    std::vector<uint32_t> ids;
    const auto alloc = [&]() {
        const auto id = Allocate();
        ids.push_back(id);
        return id;
    };
    try {
        if (desc.srv != DXGI_FORMAT_UNKNOWN) {
            const auto id = alloc();
            texture->srvCPU = cpuHeap_->GetCPUDescriptorHandleForHeapStart();
            texture->srvCPU.ptr += static_cast<SIZE_T>(id) * descriptorSize_;
            texture->srvGPU = heap_->GetGPUDescriptorHandleForHeapStart();
            texture->srvGPU.ptr += static_cast<UINT64>(id) * descriptorSize_;
            D3D12_SHADER_RESOURCE_VIEW_DESC view{};
            view.Format = desc.srv;
            view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
            view.ViewDimension = desc.layers > 1 ? D3D12_SRV_DIMENSION_TEXTURE2DARRAY
                                                 : D3D12_SRV_DIMENSION_TEXTURE2D;
            if (desc.layers > 1) {
                view.Texture2DArray.MipLevels = 1;
                view.Texture2DArray.ArraySize = desc.layers;
            } else
                view.Texture2D.MipLevels = 1;
            dx_->GetDevice()->CreateShaderResourceView(texture->native.Get(), &view,
                                                       texture->srvCPU);
            auto gpuCPU = heap_->GetCPUDescriptorHandleForHeapStart();
            gpuCPU.ptr += static_cast<SIZE_T>(id) * descriptorSize_;
            dx_->GetDevice()->CopyDescriptorsSimple(1, gpuCPU, texture->srvCPU,
                                                    D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        if (desc.flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) {
            const auto id = alloc();
            texture->uavCPU = cpuHeap_->GetCPUDescriptorHandleForHeapStart();
            texture->uavCPU.ptr += static_cast<SIZE_T>(id) * descriptorSize_;
            texture->uavGPU = heap_->GetGPUDescriptorHandleForHeapStart();
            texture->uavGPU.ptr += static_cast<UINT64>(id) * descriptorSize_;
            D3D12_UNORDERED_ACCESS_VIEW_DESC view{};
            view.Format = desc.format;
            view.ViewDimension = desc.layers > 1 ? D3D12_UAV_DIMENSION_TEXTURE2DARRAY
                                                 : D3D12_UAV_DIMENSION_TEXTURE2D;
            if (desc.layers > 1)
                view.Texture2DArray.ArraySize = desc.layers;
            dx_->GetDevice()->CreateUnorderedAccessView(texture->native.Get(), nullptr, &view,
                                                        texture->uavCPU);
            auto gpuCPU = heap_->GetCPUDescriptorHandleForHeapStart();
            gpuCPU.ptr += static_cast<SIZE_T>(id) * descriptorSize_;
            dx_->GetDevice()->CopyDescriptorsSimple(1, gpuCPU, texture->uavCPU,
                                                    D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
        }
        if (desc.dsv != DXGI_FORMAT_UNKNOWN)
            for (uint32_t layer = 0; layer < desc.layers; ++layer) {
                auto handle = dsvHeap_->GetCPUDescriptorHandleForHeapStart();
                handle.ptr += static_cast<SIZE_T>(alloc()) * dsvSize_;
                D3D12_DEPTH_STENCIL_VIEW_DESC view{};
                view.Format = desc.dsv;
                view.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2DARRAY;
                view.Texture2DArray.ArraySize = 1;
                view.Texture2DArray.FirstArraySlice = layer;
                dx_->GetDevice()->CreateDepthStencilView(texture->native.Get(), &view, handle);
                texture->depthViews.push_back(handle);
            }
        if (desc.rtv != DXGI_FORMAT_UNKNOWN) {
            auto handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
            handle.ptr += static_cast<SIZE_T>(alloc()) * rtvSize_;
            D3D12_RENDER_TARGET_VIEW_DESC view{};
            view.Format = desc.rtv;
            view.ViewDimension = D3D12_RTV_DIMENSION_TEXTURE2D;
            dx_->GetDevice()->CreateRenderTargetView(texture->native.Get(), &view, handle);
            texture->renderTarget = handle;
        }
    } catch (...) {
        for (auto id : ids)
            free_.push_back(id);
        throw;
    }
    descriptorIds_[texture.get()] = std::move(ids);
    return texture;
}
void RenderResourceManager::Release(const std::shared_ptr<RenderTexture>& texture) {
    auto found = descriptorIds_.find(texture.get());
    Retired old;
    old.fence = dx_->GetLastSubmittedFenceValue() + 1;
    old.object = texture->native;
    if (found != descriptorIds_.end()) {
        old.descriptors = std::move(found->second);
        descriptorIds_.erase(found);
    }
    retired_.push_back(std::move(old));
}
std::shared_ptr<RenderTexture> RenderResourceManager::Texture(const std::string& name,
                                                              const RenderTextureDesc& desc) {
    auto it = textures_.find(name);
    if (it != textures_.end() && it->second->desc == desc)
        return it->second;
    auto next = Make(name, desc);
    if (it != textures_.end())
        Release(it->second);
    textures_[name] = next;
    return next;
}
std::shared_ptr<RenderTexture> RenderResourceManager::ExternalTexture(const std::string& name,
                                                                      ID3D12Resource* native,
                                                                      DXGI_FORMAT srv,
                                                                      D3D12_RESOURCE_STATES state) {
    if (!native)
        throw std::invalid_argument("External render texture is null.");
    auto it = textures_.find(name);
    if (it != textures_.end() && it->second->native.Get() == native) {
        it->second->state = state;
        return it->second;
    }
    const auto d = native->GetDesc();
    RenderTextureDesc desc;
    desc.width = static_cast<uint32_t>(d.Width);
    desc.height = d.Height;
    desc.layers = d.DepthOrArraySize;
    desc.format = d.Format;
    desc.srv = srv;
    auto next = Make(name, desc, native);
    next->state = state;
    if (it != textures_.end())
        Release(it->second);
    textures_[name] = next;
    return next;
}
void RenderResourceManager::Retire(Microsoft::WRL::ComPtr<IUnknown> object) {
    if (object)
        retired_.push_back({dx_->GetLastSubmittedFenceValue() + 1, std::move(object), {}});
}
void RenderResourceManager::Collect() {
    const auto completed = dx_->GetCompletedFenceValue();
    std::erase_if(retired_, [&](const auto& item) {
        if (item.fence > completed)
            return false;
        free_.insert(free_.end(), item.descriptors.begin(), item.descriptors.end());
        return true;
    });
}
Microsoft::WRL::ComPtr<ID3D12RootSignature> PipelineCache::RootSignature(
    const std::string& key, const D3D12_ROOT_SIGNATURE_DESC& desc) {
    Microsoft::WRL::ComPtr<ID3DBlob> data, diagnostics;
    const auto result =
        D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &data, &diagnostics);
    if (FAILED(result))
        throw std::runtime_error(diagnostics
                                     ? static_cast<const char*>(diagnostics->GetBufferPointer())
                                     : "Root signature serialization failed.");
    const auto hash = Hash(data->GetBufferPointer(), data->GetBufferSize());
    auto& record = roots_[key];
    if (record.root && record.hash == hash)
        return record.root;
    Microsoft::WRL::ComPtr<ID3D12RootSignature> root;
    Require(dx_->GetDevice()->CreateRootSignature(0, data->GetBufferPointer(),
                                                  data->GetBufferSize(), IID_PPV_ARGS(&root)),
            "Root signature creation failed");
    if (record.root)
        resources_->Retire(record.root);
    record = {hash, root};
    return root;
}
ID3D12PipelineState* PipelineCache::Compute(const std::string& key,
                                            const D3D12_COMPUTE_PIPELINE_STATE_DESC& desc) {
    uint64_t hash = Hash(&desc.pRootSignature, sizeof(desc.pRootSignature));
    hash = Hash(desc.CS.pShaderBytecode, desc.CS.BytecodeLength, hash);
    hash = Hash(&desc.Flags, sizeof(desc.Flags), hash);
    auto& record = compute_[key];
    if (record.state && record.hash == hash)
        return record.state.Get();
    Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
    Require(dx_->GetDevice()->CreateComputePipelineState(&desc, IID_PPV_ARGS(&state)),
            "Compute PSO creation failed");
    if (record.state)
        resources_->Retire(record.state);
    record = {hash, state};
    return record.state.Get();
}
ID3D12PipelineState* PipelineCache::Graphics(const std::string& key,
                                             const D3D12_GRAPHICS_PIPELINE_STATE_DESC& desc) {
    auto normalized = desc;
    normalized.pRootSignature = nullptr;
    normalized.VS = normalized.PS = normalized.DS = normalized.HS = normalized.GS = {};
    normalized.InputLayout = {};
    normalized.StreamOutput = {};
    normalized.CachedPSO = {};
    uint64_t hash = Hash(&normalized, sizeof(normalized));
    hash = Hash(&desc.pRootSignature, sizeof(desc.pRootSignature), hash);
    for (const auto& shader : {desc.VS, desc.PS, desc.DS, desc.HS, desc.GS}) {
        hash = Hash(&shader.BytecodeLength, sizeof(shader.BytecodeLength), hash);
        hash = Hash(shader.pShaderBytecode, shader.BytecodeLength, hash);
    }
    hash =
        Hash(&desc.StreamOutput.RasterizedStream, sizeof(desc.StreamOutput.RasterizedStream), hash);
    for (UINT i = 0; i < desc.InputLayout.NumElements; ++i) {
        auto element = desc.InputLayout.pInputElementDescs[i];
        const auto* name = element.SemanticName;
        element.SemanticName = nullptr;
        hash = Hash(&element, sizeof(element), hash);
        if (name)
            hash = Hash(name, std::strlen(name), hash);
    }
    for (UINT i = 0; i < desc.StreamOutput.NumEntries; ++i) {
        auto element = desc.StreamOutput.pSODeclaration[i];
        const auto* name = element.SemanticName;
        element.SemanticName = nullptr;
        hash = Hash(&element, sizeof(element), hash);
        if (name)
            hash = Hash(name, std::strlen(name), hash);
    }
    hash =
        Hash(desc.StreamOutput.pBufferStrides, desc.StreamOutput.NumStrides * sizeof(UINT), hash);
    auto& record = graphics_[key];
    if (record.state && record.hash == hash)
        return record.state.Get();
    Microsoft::WRL::ComPtr<ID3D12PipelineState> state;
    Require(dx_->GetDevice()->CreateGraphicsPipelineState(&desc, IID_PPV_ARGS(&state)),
            "Graphics PSO creation failed");
    if (record.state)
        resources_->Retire(record.state);
    record = {hash, state};
    return record.state.Get();
}
void RenderDevice::Initialize(DirectXCommon* common, ShaderManager* manager) {
    dx = common;
    legacyShaders = manager;
    resources.Initialize(dx);
    shaders.Initialize(manager);
    pipelines.Initialize(dx, &resources);
    D3D12_FEATURE_DATA_D3D12_OPTIONS5 options{};
    if (SUCCEEDED(dx->GetDevice()->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options,
                                                       sizeof(options))))
        capabilities.rayTracing = options.RaytracingTier;
    for (auto model :
         {D3D_SHADER_MODEL_6_6, D3D_SHADER_MODEL_6_5, D3D_SHADER_MODEL_6_3, D3D_SHADER_MODEL_6_0}) {
        D3D12_FEATURE_DATA_SHADER_MODEL data{model};
        if (SUCCEEDED(dx->GetDevice()->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &data,
                                                           sizeof(data)))) {
            capabilities.shaderModel = data.HighestShaderModel;
            break;
        }
    }
    UINT64 frequency = 0;
    capabilities.timestamps =
        SUCCEEDED(dx->GetCommandQueue()->GetTimestampFrequency(&frequency)) && frequency > 0;
}
} // namespace Rendering
