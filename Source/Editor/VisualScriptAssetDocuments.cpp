#include "VisualScriptAssetDocuments.h"
#include "AssetManager.h"
#include "AssetCatalog.h"
#include "Scene.h"
#include "SceneDocumentManager.h"
#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#endif
namespace {
void CopyContent(VisualScriptComponent::AuthoringState& target,
                 const VisualScriptComponent::AuthoringState& source) {
    target.graph = source.graph;
    target.path = source.path;
    target.guid = source.guid;
    target.savedGraphJson = source.savedGraphJson;
    target.baselineFileText = source.baselineFileText;
    target.baselineKnown = source.baselineKnown;
    target.baselineExists = source.baselineExists;
    target.lastError = source.lastError;
}
} // namespace
VisualScriptComponent* VisualScriptAssetDocuments::Active() {
    auto it = documents_.find(active_);
    return it == documents_.end() ? nullptr : it->second.component.get();
}
bool VisualScriptAssetDocuments::Open(AssetManager& assets, Scene& scene, const std::string& guid,
                                      std::string& error) {
    const auto* record = assets.FindAsset(guid);
    if (!record || record->type != AssetType::VisualScript) {
        error = "Visual Scriptを選択してください。";
        return false;
    }
    auto found = documents_.find(guid);
    if (found != documents_.end()) {
        auto& doc = found->second;
        for (const auto& object : scene.GetGameObjects())
            for (const auto& c : object->GetComponents())
                if (const auto* script = dynamic_cast<const VisualScriptComponent*>(c.get());
                    script && script->GetScriptGuid() == guid && script->IsGraphDirty() &&
                    script->GetGraph().ToJson() != doc.component->GetGraph().ToJson()) {
                    if (doc.component->IsGraphDirty() &&
                        doc.component->GetGraph().ToJson() != doc.published) {
                        error = "ファイルとGameObjectに異なる未保存の編集があります。先に内容を統一"
                                "してください。";
                        return false;
                    }
                    auto state = doc.component->CaptureAuthoringState();
                    CopyContent(state, script->CaptureAuthoringState());
                    doc.component->RestoreAuthoringState(state);
                }
        active_ = focusTab_ = guid;
        error.clear();
        return true;
    }
    auto component = std::make_unique<VisualScriptComponent>(nullptr, record->filePath);
    component->SetAssetManager(&assets);
    component->SetScriptGuid(guid);
    if (!component->LoadGraph()) {
        error = component->GetLastError();
        return false;
    }
    bool dirty = false;
    for (const auto& object : scene.GetGameObjects())
        for (const auto& c : object->GetComponents())
            if (const auto* script = dynamic_cast<const VisualScriptComponent*>(c.get());
                script && script->GetScriptGuid() == guid && script->IsGraphDirty()) {
                if (dirty && component->GetGraph().ToJson() != script->GetGraph().ToJson()) {
                    error = "同じグラフに異なる未保存内容があります。先に内容を統一してください。";
                    return false;
                }
                auto state = component->CaptureAuthoringState();
                CopyContent(state, script->CaptureAuthoringState());
                if (!component->RestoreAuthoringState(state)) {
                    error = component->GetLastError();
                    return false;
                }
                dirty = true;
            }
    Document document;
    document.guid = guid;
    document.path = record->filePath;
    document.published = document.sharedPublished = component->GetGraph().ToJson();
    document.sharedBaseline = component->CaptureAuthoringState().baselineFileText;
    document.component = std::move(component);
    documents_[guid] = std::move(document);
    active_ = focusTab_ = guid;
    error.clear();
    return true;
}
bool VisualScriptAssetDocuments::Synchronize(Scene& scene, std::string& error) {
    if (scene.IsRuntimeUpdateEnabled() || scene.HasPendingDebugFrame())
        return true;
    for (auto& [guid, doc] : documents_) {
        if (guid != active_) {
            const VisualScriptComponent* edited = nullptr;
            for (const auto& object : scene.GetGameObjects())
                for (const auto& c : object->GetComponents())
                    if (const auto* script = dynamic_cast<const VisualScriptComponent*>(c.get());
                        script && script->GetScriptGuid() == guid &&
                        script->GetGraph().ToJson() != doc.published && script->IsGraphDirty()) {
                        if (edited && edited->GetGraph().ToJson() != script->GetGraph().ToJson()) {
                            error = "同じグラフに異なる未保存内容があります。";
                            return false;
                        }
                        edited = script;
                    }
            if (edited) {
                if (doc.component->GetGraph().ToJson() != doc.published) {
                    error = "閉じたスクリプトに異なる未保存内容があります: " + doc.path;
                    return false;
                }
                auto state = doc.component->CaptureAuthoringState();
                CopyContent(state, edited->CaptureAuthoringState());
                if (!doc.component->RestoreAuthoringState(state)) {
                    error = doc.component->GetLastError();
                    return false;
                }
                doc.published = state.graph.ToJson();
            }
        }
        const auto json = doc.component->GetGraph().ToJson();
        const auto source = doc.component->CaptureAuthoringState();
        for (const auto& object : scene.GetGameObjects())
            for (const auto& c : object->GetComponents())
                if (auto* script = dynamic_cast<VisualScriptComponent*>(c.get());
                    script && script->GetScriptGuid() == guid) {
                    const auto current = script->GetGraph().ToJson();
                    if (current != json && current != doc.published && script->IsGraphDirty()) {
                        error = "共有グラフの未保存内容が競合しています: " + doc.path;
                        return false;
                    }
                }
        for (const auto& object : scene.GetGameObjects())
            for (const auto& c : object->GetComponents())
                if (auto* script = dynamic_cast<VisualScriptComponent*>(c.get());
                    script && script->GetScriptGuid() == guid) {
                    auto state = script->CaptureAuthoringState();
                    if (state.graph.ToJson() != json ||
                        state.baselineFileText != source.baselineFileText) {
                        CopyContent(state, source);
                        if (!script->RestoreAuthoringState(state)) {
                            error = script->GetLastError();
                            return false;
                        }
                    }
                }
        doc.published = json;
    }
    error.clear();
    return true;
}
void VisualScriptAssetDocuments::Relocate(AssetManager& assets) {
    for (auto& [guid, doc] : documents_) {
        const auto path = assets.GetAssetPath(guid);
        if (!path.empty()) {
            doc.path = path;
            doc.component->RelocateScript(guid, path);
        }
    }
}
bool VisualScriptAssetDocuments::Draw(bool locked, std::string& error) {
#ifdef USE_IMGUI
    if (active_.empty())
        return false;
    if (ImGui::Begin("スクリプトファイル###Script Documents")) {
        if (ImGui::BeginTabBar("ScriptAssetTabs")) {
            for (auto& [guid, doc] : documents_) {
                const auto caption =
                    AssetPaths::Text(AssetPaths::From(doc.component->GetScriptPath()).filename()) +
                    (doc.component->IsGraphDirty() ? " ●" : "") + "###" + guid;
                const auto flags =
                    focusTab_ == guid ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None;
                if (focusTab_ == guid)
                    focusTab_.clear();
                if (ImGui::BeginTabItem(caption.c_str(), nullptr, flags)) {
                    active_ = guid;
                    ImGui::TextWrapped("%s", doc.component->GetScriptPath().c_str());
                    ImGui::TextDisabled("個別設定は各GameObjectのInspectorで編集します。");
                    ImGui::EndTabItem();
                }
            }
            ImGui::EndTabBar();
        }
        if (ImGui::Button("オブジェクトのグラフへ戻る###CloseScriptAsset"))
            active_.clear();
    }
    ImGui::End();
    if (active_.empty())
        return false;
    auto& doc = documents_.at(active_);
    if (locked) {
        ImGui::Begin("ビジュアルスクリプト###Visual Script");
        ImGui::TextUnformatted("再生・ノード停止中はファイル単体の編集をロックしています。");
        ImGui::End();
        return true;
    }
    doc.view.DrawDocument(*doc.component, AssetPaths::Text(AssetPaths::From(doc.path).filename()),
                          static_cast<uint64_t>(std::hash<std::string>{}(doc.guid)) |
                              0x8000000000000000ull);
    (void)error;
    return true;
#else
    (void)locked;
    (void)error;
    return false;
#endif
}

bool VisualScriptAssetDocuments::SynchronizeShared(SceneDocumentManager& documents,
                                                   std::string& error) {
    if (active_.empty())
        return true;
    auto& doc = documents_.at(active_);
    const auto state = doc.component->CaptureAuthoringState();
    const auto json = state.graph.ToJson();
    if (json == doc.sharedPublished && state.baselineFileText == doc.sharedBaseline)
        return true;
    if (!documents.PublishScriptAsset(state, doc.sharedPublished, error))
        return false;
    doc.sharedPublished = json;
    doc.sharedBaseline = state.baselineFileText;
    return true;
}

bool VisualScriptAssetDocuments::SaveAll(std::string& error) {
    for (const auto& [guid, doc] : documents_) {
        (void)guid;
        if (!doc.component->IsGraphDirty())
            continue;
        const auto check = doc.component->CheckGraphFile();
        if (check.status == VisualScriptComponent::GraphFileStatus::Conflict ||
            check.status == VisualScriptComponent::GraphFileStatus::ExternalChange ||
            check.status == VisualScriptComponent::GraphFileStatus::ReadError) {
            error = "保存するスクリプトに外部変更があります: " + doc.path;
            return false;
        }
    }
    for (auto& [guid, doc] : documents_) {
        (void)guid;
        if (doc.component->IsGraphDirty() && !doc.component->SaveGraph()) {
            error = doc.component->GetLastError();
            return false;
        }
    }
    error.clear();
    return true;
}

bool VisualScriptAssetDocuments::ReloadExternal(const std::string& path, std::string& error) {
    for (auto& [guid, doc] : documents_) {
        (void)guid;
        if (AssetPaths::Key(doc.path) != AssetPaths::Key(path))
            continue;
        if (!doc.component->LoadGraph(true)) {
            error = doc.component->GetLastError();
            return false;
        }
        doc.view = VisualScriptEditor{};
        doc.published = doc.sharedPublished = doc.component->GetGraph().ToJson();
        doc.sharedBaseline = doc.component->CaptureAuthoringState().baselineFileText;
    }
    error.clear();
    return true;
}
