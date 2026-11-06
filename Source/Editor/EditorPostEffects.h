#pragma once
#include "Source/Rendering/PostEffectService.h"
#include "ShaderGraphEditor.h"
#include <functional>
class AssetManager;
class Graphics;
class EditorPostEffects {
  public:
    void Initialize(AssetManager* assets, Graphics* graphics);
    bool Open(const std::string& guid, std::string& error);
    void New();
    void Draw(bool locked, const std::function<void(const std::string&)>& openGraph);

  private:
    bool Load(const std::string& guid, std::string& error);
    bool Save(bool copy);
    void Preview();
    AssetManager* assets_ = nullptr;
    Graphics* graphics_ = nullptr;
    Rendering::PostStackAsset data_, saved_, editBefore_;
    bool editing_ = false;
    std::vector<Rendering::PostStackAsset> undo_, redo_;
    std::string guid_, path_, revision_, error_, pending_, previewRevision_, featureId_;
    std::array<char, 1025> pathInput_{};
    bool open_ = false, newPending_ = false;
    double previewDeadline_ = 0;
    std::shared_ptr<std::shared_ptr<Rendering::PostEffectDefinition>> previewData_;
    ShaderGraphEditor preview_;
};
