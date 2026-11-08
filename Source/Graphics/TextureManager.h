#pragma once
#include <d3d12.h>
#include <array>
#include <map>
#include <memory>
#include <mutex>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <unordered_map>
#include <wrl.h>
#include <vector>

namespace DirectX {
class ScratchImage;
}

// 画像ファイルをGPUテクスチャへ変換し、SRVディスクリプタの番号で管理するクラス。
class TextureManager {
public:
    // SRVヒープを作成する。最初の1枠はImGui専用に予約する。
    void Initialize(ID3D12Device* device);
    // 同じファイルはキャッシュから返し、重複してGPUメモリを使わない。
    int LoadTexture(
        const std::string& filePath,
        ID3D12GraphicsCommandList* commandList,
        bool useSrgb = true);
    // GLBなどに埋め込まれたPNG／JPEGデータをファイルへ展開せず読み込む。
    int LoadTextureFromMemory(
        const std::string& cacheKey,
        const uint8_t* encodedData,
        size_t encodedSize,
        ID3D12GraphicsCommandList* commandList,
        bool useSrgb = true);
    // Assimpが展開済みRGBAとして返した埋め込み画像用。
    int LoadTextureFromRgbaMemory(
        const std::string& cacheKey,
        const uint8_t* rgbaData,
        uint32_t width,
        uint32_t height,
        ID3D12GraphicsCommandList* commandList,
        bool useSrgb = true);

    bool UpdateRgbaTexture(int handle, const uint8_t* pixels, uint32_t width, uint32_t height, ID3D12GraphicsCommandList* commands);

    // 描画時にDescriptorHeapをセットするため
    ID3D12DescriptorHeap* GetSrvHeap() const { return srvDescriptorHeap_.Get(); }

    // 描画時に使用するGPU上のハンドルを取得する
    D3D12_GPU_DESCRIPTOR_HANDLE GetSrvHandleGPU(int textureIndex) const;

    D3D12_CPU_DESCRIPTOR_HANDLE GetSrvHandleCPU(int index) const {
        if (index < 0 || static_cast<size_t>(index) >= textureCount_)
            throw std::out_of_range("Texture descriptor");
        auto h = cpuDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(descriptorSize_) * static_cast<size_t>(index);
        return h;
    }
    // Scene保存では一時的なハンドル番号ではなく、元画像のパスを記録する。
    // 無効なハンドルの場合は空文字列を返す。
    const std::string& GetTexturePath(int textureIndex) const;
    // The size of the image in pixels. False for an invalid handle.
    bool GetTextureSize(int textureIndex, uint32_t& width, uint32_t& height) const;

    // 今回送信したUploadリソースへフェンス値を付け、GPU完了済みのものだけ解放する。
    void ReleaseIntermediateResources(
        uint64_t submittedFenceValue,
        uint64_t completedFenceValue);

    // ImGui font + Editor Viewport用の予約領域を除き、ゲーム用テクスチャは4096枚まで読み込める。
    // Color and linear (Normal Map) views of one image count as two.
    static constexpr size_t kMaxTextures = 4096;
    // Why the last load returned -1, for reporting to whoever authored the asset.
    const std::string& GetLastError() const { return lastError_; }
    // Decodes an image ahead of time on any thread. The next LoadTexture of the same file and
    // color space uses the result instead of decoding on the main thread.
    void PrepareTexture(const std::string& filePath, bool useSrgb);
    // Drops results nobody asked for, so they do not keep their memory.
    void ClearPreparedTextures();
    size_t ConsumedPreparedCountForTest() const { return consumedPrepared_; }
    size_t GetTextureCount() const { return textureCount_; }
    size_t GetLiveTextureCount() const { return textureCount_ - freeSlots_.size(); }

    // --- Freeing textures between scenes. Numbers are held in many places, so only this cycle may
    // free one: start a generation, load what the next scene needs, then release what nothing
    // asked for. Every load counts as a use. ---
    void BeginGeneration() { ++generation_; }
    void MarkUsed(int textureIndex);
    // Never released: engine defaults and font pages.
    void Pin(int textureIndex);
    void PinLoaded();
    // The GPU must be idle. Returns how many were released. A released number shows magenta until it
    // is reused, so anything still holding one is visible on screen rather than showing another image.
    size_t ReleaseUnused(ID3D12GraphicsCommandList* commandList);
    static constexpr UINT kFeatureDescriptorsPerFrame = 64;
    static constexpr UINT kFeatureDescriptorCount = kFeatureDescriptorsPerFrame * 2;
    static constexpr UINT kGraphDescriptorsPerFrame = 8192;
    static constexpr UINT kEngineDescriptorCount =
        7 + kFeatureDescriptorCount + kGraphDescriptorsPerFrame * 2;
    static constexpr UINT kTextureDescriptorOffset = kEngineDescriptorCount;
    // ImGui creates a new atlas texture when dynamic fonts outgrow the current one, and keeps the
    // old one until in-flight frames finish, so it needs several descriptors, not one.
    static constexpr UINT kImGuiDescriptorCount = 16;

    bool AllocateImGuiDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE& cpu, D3D12_GPU_DESCRIPTOR_HANDLE& gpu);
    void FreeImGuiDescriptor(D3D12_CPU_DESCRIPTOR_HANDLE cpu);

    D3D12_CPU_DESCRIPTOR_HANDLE GetEditorViewportSrvHandleCPU() const {
        D3D12_CPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_;
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE GetEditorViewportSrvHandleGPU() const {
        D3D12_GPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_;
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE GetDirectionalShadowSrvHandleCPU() const {
        D3D12_CPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 2;
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE GetDirectionalShadowSrvHandleGPU() const {
        D3D12_GPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 2;
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE GetSceneHdrSrvHandleCPU() const {
        D3D12_CPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 3;
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE GetSceneHdrSrvHandleGPU() const {
        D3D12_GPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 3;
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE GetPointShadowSrvHandleCPU() const {
        D3D12_CPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 4;
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE GetPointShadowSrvHandleGPU() const {
        D3D12_GPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 4;
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE GetSceneDepthSrvHandleCPU() const {
        D3D12_CPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 5;
        return handle;
    }

    D3D12_GPU_DESCRIPTOR_HANDLE GetSceneDepthSrvHandleGPU() const {
        D3D12_GPU_DESCRIPTOR_HANDLE handle =
            srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        handle.ptr += descriptorSize_ * 5;
        return handle;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE GetUIEditorSrvCPU() const {
        auto h = srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        h.ptr += descriptorSize_ * 6;
        return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE GetUIEditorSrvGPU() const {
        auto h = srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        h.ptr += descriptorSize_ * 6;
        return h;
    }

    D3D12_CPU_DESCRIPTOR_HANDLE GetFeatureSrvCPU(UINT index) const {
        auto h = srvDescriptorHeap_->GetCPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<SIZE_T>(descriptorSize_) *
                 (7 + featureFrame_ * kFeatureDescriptorsPerFrame + index);
        return h;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE GetFeatureSrvGPU(UINT index) const {
        auto h = srvDescriptorHeap_->GetGPUDescriptorHandleForHeapStart();
        h.ptr += static_cast<UINT64>(descriptorSize_) *
                 (7 + featureFrame_ * kFeatureDescriptorsPerFrame + index);
        return h;
    }
    void BeginFeatureFrame(UINT frame) {
        featureFrame_ = frame % 2;
        featureCursor_ = 1;
        spotShadowSlot_ = 0;
        graphCursor_ = 0;
        graphTables_.clear();
    }
    UINT ReserveFeatureSrv() {
        if (featureCursor_ >= kFeatureDescriptorsPerFrame)
            throw std::runtime_error("Feature view descriptor capacity exceeded.");
        return featureCursor_++;
    }
    void SetSpotShadowSlot(UINT slot) {
        spotShadowSlot_ = slot;
    }
    UINT GetSpotShadowSlot() const {
        return spotShadowSlot_;
    }
    D3D12_GPU_DESCRIPTOR_HANDLE GetSpotShadowSrvGPU() const {
        return GetFeatureSrvGPU(spotShadowSlot_);
    }

    D3D12_GPU_DESCRIPTOR_HANDLE GraphTextureTable(const std::array<int, 8>& handles);

  private:
    UINT graphCursor_ = 0;
    std::map<std::array<int, 8>, D3D12_GPU_DESCRIPTOR_HANDLE> graphTables_;
    UINT featureFrame_ = 0, featureCursor_ = 1, spotShadowSlot_ = 0;
    uint64_t generation_ = 0;
    std::array<uint64_t, kMaxTextures> lastUsed_{};
    std::array<bool, kMaxTextures> pinned_{};
    std::vector<uint32_t> freeSlots_;
    int releasedTexture_ = -1;
    int CreateTextureFromImage(const std::string& cacheKey, const std::string& sourcePath,
                               const DirectX::ScratchImage& mipImages,
                               ID3D12GraphicsCommandList* commandList);

    struct IntermediateResourceBatch {
        uint64_t fenceValue = 0;
        std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> resources;
    };

    // TextureManagerはデバイスを所有せず、Graphics/DirectXCommonが寿命を管理する。
    ID3D12Device* device_ = nullptr;
    Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvDescriptorHeap_, cpuDescriptorHeap_;

    // 重複読み込み防止用のキャッシュ
    std::unordered_map<std::string, int> textureCache_;
    // ハンドルから保存用ファイルパスを逆引きする配列。
    std::vector<std::string> texturePaths_;

    // テクスチャリソースの配列
    Microsoft::WRL::ComPtr<ID3D12Resource> textureResources_[kMaxTextures];
    uint32_t textureCount_ = 0;

    // データ転送用の中間リソース（コマンド実行完了まで保持する必要がある）
    std::vector<Microsoft::WRL::ComPtr<ID3D12Resource>> intermediateResources_;
    std::vector<IntermediateResourceBatch> submittedIntermediateResourceBatches_;

    // ディスクリプタを1個進めるためのバイト数（GPUごとに異なる）。
    UINT descriptorSize_ = 0;
    std::array<bool, kImGuiDescriptorCount> imGuiDescriptorUsed_{};
    bool ReportTextureLimit();
    std::string lastError_;
    std::mutex preparedMutex_;
    size_t consumedPrepared_ = 0;
    std::unordered_map<std::string, std::shared_ptr<DirectX::ScratchImage>> preparedTextures_;
};
