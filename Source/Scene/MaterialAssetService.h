#pragma once
#include "MaterialAsset.h"
#include <chrono>
#include <filesystem>
class AssetManager;
class Graphics;
class Material;
class MaterialAssetService {
  public:
    MaterialAssetService(AssetManager* assets, Graphics* graphics)
        : assets_(assets), graphics_(graphics) {
    }
    std::shared_ptr<Material> Instantiate(const std::string& guid, std::string& error);
    std::shared_ptr<MaterialAssetSource> Source(const std::string& guid, std::string& error);
    bool Save(const std::string& path, const MaterialAsset& data,
              const std::string& expectedRevision, std::string& guid, std::string& error);
    bool ResolveShader(const MaterialAsset& data, std::string& shader, std::string& error);
    void Refresh(bool force = false);
    std::vector<ShaderParameterDefinition> Parameters(const std::string& guid, std::string& error);
    std::vector<ShaderTextureDefinition> Textures(const std::string& guid, std::string& error);

  private:
    bool Reload(const std::shared_ptr<MaterialAssetSource>& source);
    AssetManager* assets_;
    Graphics* graphics_;
    struct Graph {
        std::string revision, name, error;
        std::chrono::steady_clock::time_point checked{};
    };
    std::map<std::string, Graph> graphs_;
    std::map<std::string, std::shared_ptr<MaterialAssetSource>> sources_;
    std::chrono::steady_clock::time_point nextPoll_{};
};
