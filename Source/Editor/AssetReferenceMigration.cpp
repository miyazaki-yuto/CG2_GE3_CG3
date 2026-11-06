#include "AssetReferenceMigration.h"
#include "AssetCatalog.h"
#include "VisualScriptJson.h"
namespace {
using J = VisualScriptJson::JsonValue;
using namespace VisualScriptJson;
bool Visit(J& value, const std::vector<AssetPathChange>& changes, bool canonical) {
    bool changed = false;
    if (value.type == J::Type::Array) {
        for (auto& child : value.array)
            changed = Visit(child, changes, canonical) || changed;
        return changed;
    }
    if (value.type != J::Type::Object)
        return false;
    if (const auto* format = value.Find("format");
        format && format->type == J::Type::String && format->string == "CG2PrefabModel")
        canonical = true;
    if (const auto* path = value.Find("scriptPath"); path && path->type == J::Type::String) {
        const auto oldPath = path->string;
        const auto* id = value.Find("scriptGuid");
        const auto guid = id && id->type == J::Type::String ? id->string : std::string{};
        for (const auto& change : changes)
            if ((!guid.empty() && guid == change.guid) ||
                (!oldPath.empty() && AssetPaths::Key(oldPath) == AssetPaths::Key(change.from))) {
                value.object["scriptPath"] = String(canonical ? "" : change.to);
                value.object["scriptGuid"] = String(change.guid);
                changed = true;
                break;
            }
    }
    if (const auto* path = value.Find("path");
        path && path->type == J::Type::String && path->string.ends_with("/scriptPath"))
        if (auto* current = value.Find("value"); current && current->type == J::Type::String)
            for (const auto& change : changes)
                if (!current->string.empty() &&
                    AssetPaths::Key(current->string) == AssetPaths::Key(change.from)) {
                    value.object["path"] =
                        String(path->string.substr(0, path->string.size() - 10) + "scriptGuid");
                    value.object["value"] = String(change.guid);
                    changed = true;
                    break;
                }
    for (auto& [key, child] : value.object) {
        if ((key == "baselineJson" || key == "overridesJson") && child.type == J::Type::String &&
            !child.string.empty()) {
            J embedded;
            std::string error;
            if (JsonParser(child.string).Parse(embedded, error) &&
                Visit(embedded, changes, key == "baselineJson")) {
                child = String(Dump(embedded));
                changed = true;
            }
        } else if (child.type == J::Type::Object || child.type == J::Type::Array)
            changed = Visit(child, changes, canonical) || changed;
    }
    return changed;
}
} // namespace
std::string AssetReferenceMigration::Rewrite(const std::string& text,
                                             const std::vector<AssetPathChange>& changes) {
    J value;
    std::string error;
    if (!VisualScriptJson::JsonParser(text).Parse(value, error))
        return text;
    return Visit(value, changes, false) ? VisualScriptJson::Dump(value) : text;
}
