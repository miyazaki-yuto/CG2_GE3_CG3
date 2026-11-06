#pragma once
#include "VisualScriptComponent.h"
#include "VisualScriptEditor.h"
#include <map>
#include <memory>
class AssetManager;
class Scene;
class SceneDocumentManager;
class VisualScriptAssetDocuments {
  public:
    struct Document {
        std::string guid, path, published, sharedPublished, sharedBaseline;
        std::unique_ptr<VisualScriptComponent> component;
        VisualScriptEditor view;
    };
    bool Open(AssetManager& assets, Scene& scene, const std::string& guid, std::string& error);
    bool Draw(bool locked, std::string& error);
    bool Synchronize(Scene& scene, std::string& error);
    void Relocate(AssetManager& assets);
    bool SaveAll(std::string& error);
    bool ReloadExternal(const std::string& path, std::string& error);
    bool SynchronizeShared(SceneDocumentManager& documents, std::string& error);
    const std::string& ActiveGuid() const {
        return active_;
    }
    VisualScriptComponent* Active();
    const std::map<std::string, Document>& Documents() const {
        return documents_;
    }
    std::string TakeBehaviorRequest(std::string& graph){for(auto& [id,doc]:documents_){(void)id;auto guid=doc.view.TakeBehaviorAssetRequest(graph);if(!guid.empty())return guid;}return {};}
    void FocusBehavior(const std::string& asset,const std::string& graph){if(auto it=documents_.find(asset);it!=documents_.end())it->second.view.FocusBehaviorGraph(graph);}
    std::string TakeCommonAssetRequest(){for(auto& [id,doc]:documents_){(void)id;auto request=doc.view.TakeCommonAssetRequest();if(!request.empty())return request;}return {};}
    void Close() {
        active_.clear();
    }

  private:
    std::map<std::string, Document> documents_;
    std::string active_, focusTab_;
};
