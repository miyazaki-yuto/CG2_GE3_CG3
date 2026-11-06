#pragma once
#include "PrefabManager.h"
#include "VisualScriptJson.h"
namespace EngineAPI {
class PrefabEdit {
  public:
    using Preview = PrefabManager::Preview;
    static std::string Describe(PrefabManager &manager, GameObject &root, std::string &error) {
        std::vector<PrefabOverrideService::Change> changes;
        std::string revision;
        if (!manager.GetChanges(root, changes, revision, error))
            return {};
        using namespace VisualScriptJson;
        auto result = Object(), items = Array();
        for (const auto &c : changes) {
            auto item = Object();
            item.object = {{"id", String(c.id)},
                           {"path", String(c.path)},
                           {"property", String(c.property)},
                           {"label", String(c.label)},
                           {"kind", String(c.kind)},
                           {"prefab", c.prefab},
                           {"instance", c.instance},
                           {"placement", Boolean(c.placement)},
                           {"unapplied", Boolean(c.unapplied)},
                           {"reason", String(c.reason)}};
            items.array.push_back(item);
        }
        result.object = {{"format", String("CG2PrefabContext")},
                         {"version", Number(1)},
                         {"baseRevision", String(revision)},
                         {"changes", items}};
        return Dump(result);
    }
    // Empty change list means all changes except root placement.
    static bool Plan(PrefabManager &manager, Scene &scene, GameObject &root,
                     PrefabManager::EditOperation operation,
                     const std::vector<std::string> &changes, Preview &preview,
                     std::string &error) {
        return manager.PreviewEdit(scene, root, operation, changes, preview, error);
    }
    static bool Plan(PrefabManager &manager, Scene &scene, GameObject &root,
                     const std::string &json, Preview &preview, std::string &error) {
        return manager.PreviewPatch(scene, root, json, preview, error);
    }
    // Use returned files plus before/after scene snapshots in EditorHistory::CommitFiles for Undo.
    static bool Commit(PrefabManager &manager, Scene &scene, const Preview &preview,
                       std::vector<PrefabFileChange> &files, std::string &error) {
        return manager.CommitEdit(scene, preview, files, error);
    }
    static bool Pin(PrefabManager &manager, GameObject &root, const std::string &path,
                    std::string &error) {
        return manager.PinProperty(root, path, error);
    }
    static std::string Schema() {
        return PrefabManager::ExportEditSchema();
    }
};
} // namespace EngineAPI
