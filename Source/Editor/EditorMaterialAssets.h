#pragma once
#include "MaterialAsset.h"
#include "ShaderGraphEditor.h"
#include <functional>
class AssetManager;
class Graphics;
class Material;
class Model;
class GameObject;
class EditorMaterialAssets {
  public:
    void Initialize(AssetManager* assets, Graphics* graphics);
    bool Open(const std::string& guid, std::string& error);
    void Draw(bool locked, std::shared_ptr<Model> model,
              const std::function<void(const std::string&)>& openGraph);
    bool ImportOverrides(const Material& material, std::string& error);
    static std::string SaveDialog(const std::string& name = "NewMaterial.material");
    static bool CreateFromGraph(ShaderGraphEditor& graph, const std::string& path,
                                std::string& guid, std::string& error);
    bool SaveAppearance(const Material& material, const std::string& path, std::string& error);
    static void ForgetPrefabOverride(GameObject& object, const std::string& component,
                                     uint32_t slot, const std::string& kind, const std::string& id);

  private:
    bool Load(const std::string& guid, std::string& error);
    void Restore(const MaterialAsset& data);
    void Record(const MaterialAsset& before);
    AssetManager* assets_ = nullptr;
    Graphics* graphics_ = nullptr;
    MaterialAsset data_, saved_, editBefore_;
    std::shared_ptr<Material> previewMaterial_;
    ShaderGraphEditor preview_;
    std::string guid_, path_, revision_, message_, pending_;
    std::vector<MaterialAsset> undo_, redo_;
    MaterialValues import_;
    std::set<std::string> importParameters_, importTextures_;
    double nextDiskCheck_ = 0;
    int precision_ = 0;
    bool open_ = false, focus_ = false, editing_ = false, showImport_ = false;
};
