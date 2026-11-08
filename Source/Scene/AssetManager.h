#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

class Graphics;
class Model;
class Material;
class MaterialAssetService;
namespace Rendering {
class PostEffectService;
}

// SceneやComponentがAssetを参照するときに使用する永続ID。
// ファイルパスとは独立しているため、Assetを移動しても値は変わらない。
using AssetGuid = std::string;

enum class AssetType {
    Model,
    Texture,
    Prefab,
    Scene,
    Font,
    VisualScript,
    ShaderGraph,
    Material,
    PostStack,
    AssetGuide,
    Event,
    Starter,
    TuningPreset
};

struct AssetInfo {
    AssetGuid guid;
    AssetType type = AssetType::Texture;
    std::string filePath;
};

// モデルとテクスチャをGUIDで一元管理するクラス。
//
// Assetの隣に「画像.png.meta」のようなファイルを作り、GUIDを保存する。
// Assetと.metaを一緒に移動すれば、Scene内のGUID参照はそのまま利用できる。
// Assetだけを移動した場合も、サイズと内容ハッシュが一致すれば.metaを追従させる。
class AssetManager {
public:
  AssetManager();
  ~AssetManager();

  AssetManager(const AssetManager&) = delete;
  AssetManager& operator=(const AssetManager&) = delete;

  // assetRootDirectory以下にある.metaを走査してGUIDデータベースを構築する。
  bool Initialize(Graphics* graphics, const std::string& assetRootDirectory = "Resources");
  void RefreshAssets();
  MaterialAssetService& Materials();
  Rendering::PostEffectService& Effects();
  std::shared_ptr<Material> LoadMaterial(const std::string& guid, std::string* error = nullptr);

  // 初めて選択されたファイルには.metaを作成する。
  // 既に.metaがある場合は、そこに保存済みのGUIDを再利用する。
  AssetGuid ImportModel(const std::string& filePath, std::string* errorMessage = nullptr);
  AssetGuid ImportTexture(const std::string& filePath, std::string* errorMessage = nullptr);
  AssetGuid ImportPrefab(const std::string& filePath, std::string* errorMessage = nullptr);

  AssetGuid ImportVisualScript(const std::string& filePath, std::string* errorMessage = nullptr);
  AssetGuid Import(const std::string& filePath, AssetType type,
                   std::string* errorMessage = nullptr) {
      return ImportAsset(filePath, type, errorMessage);
  }
    static bool DetectType(const std::string& path,AssetType& type);
    // Gives an asset that has no .meta a new GUID without loading it. Needs no Graphics, so
    // it can run from the command line. Run it once and commit the result: another machine
    // running it for the same file would generate a different GUID.
    static bool CreateMissingMeta(const std::string& filePath, std::string& error);
    static const char* TypeName(AssetType type);
    AssetGuid ImportFont(const std::string& filePath, std::string* errorMessage = nullptr);
    uint64_t GetRevision() const { return revision_; }
    std::vector<AssetInfo> GetAssets(AssetType type) const;
    AssetGuid ImportScene(const std::string& filePath, std::string* errorMessage = nullptr);
    const std::string& GetAssetRootDirectory() const { return assetRootDirectory_; }
    bool IsAssetPathAllowed(const std::string& path) const { return IsInsideAssetRoot(path); }

    // 同じGUIDを何度Loadしても、同じGPUリソースを返す。
    std::shared_ptr<Model> LoadModel(
        const AssetGuid& guid,
        bool skySphere = false,
        std::string* errorMessage = nullptr);
    bool ReloadModel(const AssetGuid& guid, std::string* errorMessage = nullptr);
    int LoadTexture(
        const AssetGuid& guid,
        std::string* errorMessage = nullptr);
    // Normal Mapなど、ガンマ補正せず数値として読むTexture用。
    int LoadLinearTexture(
        const AssetGuid& guid,
        std::string* errorMessage = nullptr);

    // Between scenes, once the new scene exists and the old one is gone: drops models nothing uses
    // and frees every texture the new scene did not ask for. Returns the textures freed.
    size_t ReleaseUnusedAssets();

    const AssetInfo* FindAsset(const AssetGuid& guid) const;
    AssetGuid FindGuidByPath(const std::string& filePath) const;
    AssetGuid FindTextureGuidByHandle(int textureHandle) const;
    std::string GetAssetPath(const AssetGuid& guid) const;
    Graphics* GetGraphics()const{return graphics_;}
    std::size_t GetAssetCount() const { return assetsByGuid_.size(); }
    const std::string& GetLastError() const { return lastError_; }

private:
    int LoadTextureInternal(
        const AssetGuid& guid,
        bool useSrgb,
        std::string* errorMessage);
    AssetGuid ImportAsset(
        const std::string& filePath,
        AssetType expectedType,
        std::string* errorMessage);
    bool ResolveRecordPath(AssetInfo& asset);
    const std::string& TextureLoadError() const;
    bool IsInsideAssetRoot(const std::string& filePath) const;
    void SetError(
        const std::string& message,
        std::string* errorMessage);

    std::unique_ptr<MaterialAssetService> materials_;
    std::unique_ptr<Rendering::PostEffectService> effects_;
    uint64_t revision_ = 0;
    Graphics* graphics_ = nullptr;
    std::string assetRootDirectory_;
    std::unordered_map<AssetGuid, AssetInfo> assetsByGuid_;
    std::unordered_map<std::string, AssetGuid> guidByNormalizedPath_;

    // Modelは頂点・インデックス等を共有し、Drawごとの行列は動的バッファへ書く。
    // そのため複数GameObjectが同じshared_ptr<Model>を安全に利用できる。
    std::unordered_map<std::string, std::shared_ptr<Model>> modelCache_;
    std::unordered_map<AssetGuid, int> textureCache_;
    std::unordered_map<int, AssetGuid> textureGuidByHandle_;
    std::string lastError_;
};
