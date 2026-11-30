#include "TextureManager.h"
#include "Diagnostics.h"
#include "DX12Utility.h"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <utility>
#include "externals/DirectXTex/DirectXTex.h"

namespace {

DirectX::ScratchImage LoadTextureFile(
    const std::string& filePath,
    bool useSrgb,
    bool& succeeded) {
    succeeded = false;
    // WICを使ってpngなどを読み込み、GPUで扱える画像データに変換する。
    DirectX::ScratchImage image{};
    const std::wstring filePathW = DX12Utility::ConvertString(filePath);

    // WIC_FLAGS_FORCE_SRGBにより、色テクスチャをsRGBとして扱う。
    HRESULT hr = DirectX::LoadFromWICFile(
        filePathW.c_str(),
        useSrgb
            ? DirectX::WIC_FLAGS_FORCE_SRGB
            : DirectX::WIC_FLAGS_IGNORE_SRGB,
        nullptr,
        image);
    if (FAILED(hr)) {
        return {};
    }

    // 縮小表示でも粗くなりにくいように、ミップマップを自動生成する。
    DirectX::ScratchImage mipImages{};
    hr = DirectX::GenerateMipMaps(
        image.GetImages(),
        image.GetImageCount(),
        image.GetMetadata(),
        useSrgb ? DirectX::TEX_FILTER_SRGB : DirectX::TEX_FILTER_DEFAULT,
        0,
        mipImages);
    if (FAILED(hr)) {
        return {};
    }

    succeeded = true;
    return mipImages;
}

DirectX::ScratchImage LoadTextureMemory(
    const uint8_t* encodedData,
    size_t encodedSize,
    bool useSrgb,
    bool& succeeded) {
    succeeded = false;
    if (encodedData == nullptr || encodedSize == 0) {
        return {};
    }

    DirectX::ScratchImage image{};
    HRESULT hr = DirectX::LoadFromWICMemory(
        encodedData,
        encodedSize,
        useSrgb
            ? DirectX::WIC_FLAGS_FORCE_SRGB
            : DirectX::WIC_FLAGS_IGNORE_SRGB,
        nullptr,
        image);
    if (FAILED(hr)) {
        return {};
    }

    DirectX::ScratchImage mipImages{};
    hr = DirectX::GenerateMipMaps(
        image.GetImages(),
        image.GetImageCount(),
        image.GetMetadata(),
        useSrgb ? DirectX::TEX_FILTER_SRGB : DirectX::TEX_FILTER_DEFAULT,
        0,
        mipImages);
    if (FAILED(hr)) {
        return {};
    }

    succeeded = true;
    return mipImages;
}

DirectX::ScratchImage LoadRgbaTextureMemory(
    const uint8_t* rgbaData,
    uint32_t width,
    uint32_t height,
    bool useSrgb,
    bool& succeeded) {
    succeeded = false;
    if (rgbaData == nullptr || width == 0 || height == 0) {
        return {};
    }

    DirectX::ScratchImage image{};
    HRESULT hr = image.Initialize2D(
        useSrgb
            ? DXGI_FORMAT_R8G8B8A8_UNORM_SRGB
            : DXGI_FORMAT_R8G8B8A8_UNORM,
        width,
        height,
        1,
        1);
    if (FAILED(hr) || image.GetImageCount() == 0) {
        return {};
    }
    const DirectX::Image* destination = image.GetImage(0, 0, 0);
    if (destination == nullptr) {
        return {};
    }
    const size_t sourceRowPitch = static_cast<size_t>(width) * 4;
    for (uint32_t row = 0; row < height; ++row) {
        std::memcpy(
            destination->pixels + destination->rowPitch * row,
            rgbaData + sourceRowPitch * row,
            sourceRowPitch);
    }

    DirectX::ScratchImage mipImages{};
    hr = DirectX::GenerateMipMaps(
        image.GetImages(),
        image.GetImageCount(),
        image.GetMetadata(),
        useSrgb ? DirectX::TEX_FILTER_SRGB : DirectX::TEX_FILTER_DEFAULT,
        0,
        mipImages);
    if (FAILED(hr)) {
        return {};
    }

    succeeded = true;
    return mipImages;
}

} // namespace

void TextureManager::Initialize(ID3D12Device* device) {
    assert(device != nullptr);

    device_ = device;
    cpuDescriptorHeap_ = DX12Utility::CreateDescriptorHeap(
        device, D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, static_cast<UINT>(kMaxTextures), false);
    // CPU/GPUハンドルを次のSRVへ進める際に必要な間隔を取得する。
    descriptorSize_ = device_->GetDescriptorHandleIncrementSize(
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

    // ImGui font/Editor Viewport用2枠 + ゲーム用テクスチャを1つのshaderVisibleヒープに確保する。
    srvDescriptorHeap_ = DX12Utility::CreateDescriptorHeap(
        device_,
        D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV,
        static_cast<UINT>(kMaxTextures) + kEngineDescriptorCount + kImGuiDescriptorCount,
        true);
    imGuiDescriptorUsed_.fill(false);
}

bool TextureManager::ReportTextureLimit() {
    lastError_.clear();
    if (textureCount_ < kMaxTextures || !freeSlots_.empty()) {
        return false;
    }
    lastError_ = "Texture limit reached (" + std::to_string(kMaxTextures) + ").";
    Diagnostics::Report(Diagnostics::Severity::Error, Diagnostics::Source::Texture, lastError_);
    return true;
}

bool TextureManager::AllocateImGuiDescriptor(
    D3D12_CPU_DESCRIPTOR_HANDLE& cpu,
    D3D12_GPU_DESCRIPTOR_HANDLE& gpu) {
    for (UINT slot = 0; slot < kImGuiDescriptorCount; ++slot) {
        if (imGuiDescriptorUsed_[slot]) {
            continue;
        }
        imGuiDescriptorUsed_[slot] = true;
        const SIZE_T offset = static_cast<SIZE_T>(descriptorSize_) *
            (kTextureDescriptorOffset + kMaxTextures + slot);
        cpu = srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        gpu = srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        cpu.ptr += offset;
        gpu.ptr += offset;
        return true;
    }
    Diagnostics::Report(
        Diagnostics::Severity::Error,
        Diagnostics::Source::Texture,
        "ImGui descriptor pool is full (" +
            std::to_string(kImGuiDescriptorCount) + " slots in use).");
    return false;
}

void TextureManager::FreeImGuiDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE cpu) {
    const SIZE_T start = srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart().ptr +
        static_cast<SIZE_T>(descriptorSize_) * (kTextureDescriptorOffset + kMaxTextures);
    if (cpu.ptr < start) {
        return;
    }
    const SIZE_T slot = (cpu.ptr - start) / descriptorSize_;
    if (slot < kImGuiDescriptorCount) {
        imGuiDescriptorUsed_[slot] = false;
    }
}

int TextureManager::LoadTexture(
    const std::string& filePath,
    ID3D12GraphicsCommandList* commandList,
    bool useSrgb) {
    assert(device_ != nullptr);
    assert(commandList != nullptr);

    // 一度読み込んだ画像は、同じ番号を返して再読み込みを避ける。
    // 同じ画像でもColor TextureとNormal Mapでは色空間が異なるため、別SRVとして管理する。
    const std::string cacheKey = filePath + (useSrgb ? "|srgb" : "|linear");
    const auto cacheIt = textureCache_.find(cacheKey);
    if (cacheIt != textureCache_.end()) {
        MarkUsed(cacheIt->second);
        return cacheIt->second;
    }

    if (ReportTextureLimit()) {
        return -1;
    }

    {
        std::scoped_lock lock(preparedMutex_);
        const auto prepared = preparedTextures_.find(cacheKey);
        if (prepared != preparedTextures_.end()) {
            const int handle = CreateTextureFromImage(
                cacheKey, filePath, *prepared->second, commandList);
            preparedTextures_.erase(prepared);
            ++consumedPrepared_;
            return handle;
        }
    }

    // 1. 画像を読み込み、ミップマップを含むCPU側データを作る。
    bool textureLoaded = false;
    DirectX::ScratchImage mipImages =
        LoadTextureFile(filePath, useSrgb, textureLoaded);
    if (!textureLoaded) {
        return -1;
    }
    return CreateTextureFromImage(
        cacheKey, filePath, mipImages, commandList);
}

void TextureManager::PrepareTexture(const std::string& filePath, bool useSrgb) {
    bool loaded = false;
    DirectX::ScratchImage image = LoadTextureFile(filePath, useSrgb, loaded);
    if (loaded) {
        std::scoped_lock lock(preparedMutex_);
        preparedTextures_[filePath + (useSrgb ? "|srgb" : "|linear")] =
            std::make_shared<DirectX::ScratchImage>(std::move(image));
    }
}

void TextureManager::ClearPreparedTextures() {
    std::scoped_lock lock(preparedMutex_);
    preparedTextures_.clear();
}

int TextureManager::LoadTextureFromMemory(
    const std::string& cacheKey,
    const uint8_t* encodedData,
    size_t encodedSize,
    ID3D12GraphicsCommandList* commandList,
    bool useSrgb) {
    assert(device_ != nullptr);
    assert(commandList != nullptr);

    const std::string typedCacheKey =
        cacheKey + (useSrgb ? "|srgb" : "|linear");
    const auto cacheIt = textureCache_.find(typedCacheKey);
    if (cacheIt != textureCache_.end()) {
        MarkUsed(cacheIt->second);
        return cacheIt->second;
    }
    if (ReportTextureLimit()) {
        return -1;
    }

    bool textureLoaded = false;
    DirectX::ScratchImage mipImages = LoadTextureMemory(
        encodedData, encodedSize, useSrgb, textureLoaded);
    if (!textureLoaded) {
        return -1;
    }
    return CreateTextureFromImage(
        typedCacheKey, cacheKey, mipImages, commandList);
}

int TextureManager::LoadTextureFromRgbaMemory(
    const std::string& cacheKey,
    const uint8_t* rgbaData,
    uint32_t width,
    uint32_t height,
    ID3D12GraphicsCommandList* commandList,
    bool useSrgb) {
    assert(device_ != nullptr);
    assert(commandList != nullptr);

    const std::string typedCacheKey =
        cacheKey + (useSrgb ? "|srgb" : "|linear");
    const auto cacheIt = textureCache_.find(typedCacheKey);
    if (cacheIt != textureCache_.end()) {
        MarkUsed(cacheIt->second);
        return cacheIt->second;
    }
    if (ReportTextureLimit()) {
        return -1;
    }

    bool textureLoaded = false;
    DirectX::ScratchImage mipImages = LoadRgbaTextureMemory(
        rgbaData, width, height, useSrgb, textureLoaded);
    if (!textureLoaded) {
        return -1;
    }
    return CreateTextureFromImage(
        typedCacheKey, cacheKey, mipImages, commandList);
}

bool TextureManager::UpdateRgbaTexture(int handle, const uint8_t* pixels, uint32_t width, uint32_t height, ID3D12GraphicsCommandList* commands) {
    if (handle < 0 || static_cast<uint32_t>(handle) >= textureCount_ || !textureResources_[handle] || pixels == nullptr || commands == nullptr) { return false; }
    auto* texture = textureResources_[handle].Get();
    const auto desc = texture->GetDesc();
    if (desc.Width != width || desc.Height != height) { return false; }
    bool loaded = false;
    auto image = LoadRgbaTextureMemory(pixels,width,height,desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,loaded);
    if (!loaded || image.GetMetadata().mipLevels != desc.MipLevels) { return false; }
    D3D12_RESOURCE_BARRIER barrier{}; barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = texture; barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    commands->ResourceBarrier(1,&barrier);
    intermediateResources_.push_back(DX12Utility::UploadTextureData(texture,image,device_,commands));
    return true;
}

int TextureManager::CreateTextureFromImage(
    const std::string& cacheKey,
    const std::string& sourcePath,
    const DirectX::ScratchImage& mipImages,
    ID3D12GraphicsCommandList* commandList) {
    const DirectX::TexMetadata& metadata = mipImages.GetMetadata();
    // A number freed by an earlier scene is reused first, so the limit counts live textures.
    uint32_t slot = textureCount_;
    if (!freeSlots_.empty()) {
        slot = freeSlots_.back();
        freeSlots_.pop_back();
    } else {
        ++textureCount_;
        texturePaths_.emplace_back();
    }
    textureResources_[slot] =
        DX12Utility::CreateTextureResource(device_, metadata);

    Microsoft::WRL::ComPtr<ID3D12Resource> intermediateResource =
        DX12Utility::UploadTextureData(
            textureResources_[slot].Get(),
            mipImages,
            device_,
            commandList);
    intermediateResources_.push_back(std::move(intermediateResource));

    D3D12_CPU_DESCRIPTOR_HANDLE srvHandleCPU =
        srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
    srvHandleCPU.ptr += descriptorSize_ *
        (kTextureDescriptorOffset + slot);

    D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = metadata.format;
    srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
    srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = static_cast<UINT>(metadata.mipLevels);
    device_->CreateShaderResourceView(
        textureResources_[slot].Get(),
        &srvDesc,
        srvHandleCPU);
    auto staging = cpuDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
    staging.ptr += static_cast<SIZE_T>(descriptorSize_) * slot;
    device_->CreateShaderResourceView(textureResources_[slot].Get(), &srvDesc, staging);

    const int textureIndex = static_cast<int>(slot);
    textureCache_[cacheKey] = textureIndex;
    texturePaths_[slot] = sourcePath;
    lastUsed_[slot] = generation_;
    pinned_[slot] = false;
    return textureIndex;
}

void TextureManager::MarkUsed(int textureIndex) {
    if (textureIndex >= 0 && static_cast<uint32_t>(textureIndex) < textureCount_) {
        lastUsed_[static_cast<size_t>(textureIndex)] = generation_;
    }
}

void TextureManager::Pin(int textureIndex) {
    if (textureIndex >= 0 && static_cast<uint32_t>(textureIndex) < textureCount_) {
        pinned_[static_cast<size_t>(textureIndex)] = true;
    }
}

void TextureManager::PinLoaded() {
    for (uint32_t index = 0; index < textureCount_; ++index) {
        if (textureResources_[index]) { pinned_[index] = true; }
    }
}

size_t TextureManager::ReleaseUnused(ID3D12GraphicsCommandList* commandList) {
    if (releasedTexture_ < 0 && commandList != nullptr) {
        constexpr uint8_t magenta[] = {255, 0, 255, 255, 255, 0, 255, 255, 255, 0, 255, 255, 255, 0, 255, 255};
        releasedTexture_ = LoadTextureFromRgbaMemory("__CG2ReleasedTexture", magenta, 2, 2, commandList, true);
        Pin(releasedTexture_);
    }
    size_t released = 0;
    for (uint32_t index = 0; index < textureCount_; ++index) {
        if (!textureResources_[index] || pinned_[index] || lastUsed_[index] == generation_) { continue; }
        // Handed to the upload list, which frees it once the GPU has passed this frame.
        intermediateResources_.push_back(std::move(textureResources_[index]));
        textureResources_[index].Reset();
        D3D12_SHADER_RESOURCE_VIEW_DESC view{};
        view.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        view.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        view.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        view.Texture2D.MipLevels = 1;
        ID3D12Resource* placeholder = releasedTexture_ >= 0 ? textureResources_[releasedTexture_].Get() : nullptr;
        if (placeholder != nullptr) {
            view.Format = placeholder->GetDesc().Format;
            view.Texture2D.MipLevels = placeholder->GetDesc().MipLevels;
        }
        auto shaderVisible = srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        shaderVisible.ptr += descriptorSize_ * (kTextureDescriptorOffset + index);
        device_->CreateShaderResourceView(placeholder, &view, shaderVisible);
        auto staging = cpuDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        staging.ptr += static_cast<SIZE_T>(descriptorSize_) * index;
        device_->CreateShaderResourceView(placeholder, &view, staging);
        texturePaths_[index].clear();
        freeSlots_.push_back(index);
        ++released;
    }
    if (released > 0) {
        std::erase_if(textureCache_, [this](const auto& entry) {
            return !textureResources_[static_cast<size_t>(entry.second)];
        });
    }
    return released;
}

bool TextureManager::GetTextureSize(int textureIndex, uint32_t& width, uint32_t& height) const {
    if (textureIndex < 0 || static_cast<size_t>(textureIndex) >= kMaxTextures || !textureResources_[textureIndex]) {
        return false;
    }
    const auto desc = textureResources_[textureIndex]->GetDesc();
    width = static_cast<uint32_t>(desc.Width);
    height = desc.Height;
    return true;
}

const std::string& TextureManager::GetTexturePath(int textureIndex) const {
    static const std::string kEmptyPath;
    if (textureIndex < 0 ||
        textureIndex >= static_cast<int>(texturePaths_.size())) {
        return kEmptyPath;
    }
    return texturePaths_[static_cast<size_t>(textureIndex)];
}

D3D12_GPU_DESCRIPTOR_HANDLE TextureManager::GetSrvHandleGPU(int textureIndex) const {
    assert(textureIndex >= 0 && textureIndex < static_cast<int>(textureCount_));

    // 描画時はCPUハンドルではなく、このGPUハンドルをルートディスクリプタテーブルへ渡す。
    D3D12_GPU_DESCRIPTOR_HANDLE handle =
        srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
    handle.ptr += descriptorSize_ *
        (kTextureDescriptorOffset + textureIndex);
    return handle;
}

void TextureManager::ReleaseIntermediateResources(
    uint64_t submittedFenceValue,
    uint64_t completedFenceValue) {
    // 今回のコマンドリストに含まれたUploadリソースへ、完了判定用のフェンス値を付ける。
    if (!intermediateResources_.empty()) {
        IntermediateResourceBatch batch{};
        batch.fenceValue = submittedFenceValue;
        batch.resources = std::move(intermediateResources_);
        submittedIntermediateResourceBatches_.push_back(std::move(batch));
        intermediateResources_.clear();
    }

    // GPUが該当フェンスまで完了したバッチだけを破棄する。
    // 未完了のUploadリソースは次フレーム以降も保持される。
    const auto removeBegin = std::remove_if(
        submittedIntermediateResourceBatches_.begin(),
        submittedIntermediateResourceBatches_.end(),
        [completedFenceValue](const IntermediateResourceBatch& batch) {
            return batch.fenceValue <= completedFenceValue;
        });
    submittedIntermediateResourceBatches_.erase(
        removeBegin, submittedIntermediateResourceBatches_.end());
}

D3D12_GPU_DESCRIPTOR_HANDLE TextureManager::GraphTextureTable(const std::array<int, 8>& handles) {
    if (auto it = graphTables_.find(handles); it != graphTables_.end())
        return it->second;
    if (graphCursor_ + 8 > kGraphDescriptorsPerFrame)
        throw std::runtime_error("Graph material descriptor capacity exceeded.");
    auto cpu = srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
    auto gpu = srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
    const auto index =
        7 + kFeatureDescriptorCount + featureFrame_ * kGraphDescriptorsPerFrame + graphCursor_;
    cpu.ptr += static_cast<SIZE_T>(descriptorSize_) * index;
    gpu.ptr += static_cast<UINT64>(descriptorSize_) * index;
    for (UINT i = 0; i < 8; ++i) {
        auto dst = cpu;
        dst.ptr += static_cast<SIZE_T>(descriptorSize_) * i;
        device_->CopyDescriptorsSimple(1, dst, GetSrvHandleCPU(handles[i]),
                                       D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
    }
    graphCursor_ += 8;
    graphTables_[handles] = gpu;
    return gpu;
}
