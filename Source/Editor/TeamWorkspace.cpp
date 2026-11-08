#include "Localization.h"
#include "MaterialAsset.h"
#include "ModelImport.h"
#include "Source/Rendering/PostEffectData.h"
#include "TeamWorkspace.h"
#include "CoauthorData.h"
#include "Source/Rendering/RenderPipeline.h"
#include "VisualScriptAuthoring.h"
#include "SceneSerializer.h"
#include "GameProject.h"
#include "AssetManager.h"
#include "PrefabOverrideService.h"
#include <Windows.h>
#include <objbase.h>
#include <algorithm>
#include <functional>
#include <fstream>
#include <map>
#include <set>

using J = TeamWorkspace::Json;
namespace {
std::string Field(const J& v, const std::string& key) {
    const auto* f = v.Find(key);
    return f && f->type == J::Type::String ? f->string : "";
}
void Strip(J& v) {
    if (v.type == J::Type::Object) {
        if (Field(v, "type") == "VisualScript") {
            v.object.erase("breakpoints");
            v.object.erase("functionBreakpoints");
            if (auto it = v.object.find("scriptPath");
                it != v.object.end() && it->second.type == J::Type::String)
                it->second.string = TeamWorkspace::PortablePath(it->second.string);
        }
        for (auto& [key, f] : v.object) {
            (void)key;
            Strip(f);
        }
    } else if (v.type == J::Type::Array)
        for (auto& f : v.array)
            Strip(f);
}
std::string Identity(const J& v) {
    for (const auto* key : {"authoringId", "prefabObjectId", "id"}) {
        const auto* f = v.Find(key);
        if (f && f->type == J::Type::String && !f->string.empty())
            return f->string;
        if (f && f->type == J::Type::Number)
            return VisualScriptJson::Dump(*f);
    }
    return {};
}
bool Index(const J& v, std::map<std::string, const J*>& values) {
    if (v.type != J::Type::Array || v.array.empty())
        return false;
    for (const auto& f : v.array) {
        auto id = Identity(f);
        if (id.empty() || !values.emplace(id, &f).second)
            return false;
    }
    return true;
}
void CompareValues(const J& a, const J& b, const std::string& path,
                   std::vector<TeamWorkspace::Difference>& changes, size_t depth = 0) {
    if (changes.size() >= 512 || depth > 128 ||
        VisualScriptJson::Dump(a) == VisualScriptJson::Dump(b))
        return;
    const auto recurse = [&](const auto& av, const auto& bv) {
        std::set<std::string> keys;
        for (const auto& [k, v] : av) {
            (void)v;
            keys.insert(k);
        }
        for (const auto& [k, v] : bv) {
            (void)v;
            keys.insert(k);
        }
        for (const auto& k : keys) {
            auto ai = av.find(k), bi = bv.find(k);
            J empty;
            CompareValues(ai == av.end() ? empty : *ai->second,
                          bi == bv.end() ? empty : *bi->second, path + "/" + k, changes, depth + 1);
        }
    };
    if (a.type == J::Type::Object && b.type == J::Type::Object) {
        std::map<std::string, const J*> av, bv;
        for (const auto& [k, v] : a.object)
            av[k] = &v;
        for (const auto& [k, v] : b.object)
            bv[k] = &v;
        recurse(av, bv);
        return;
    }
    std::map<std::string, const J*> av, bv;
    if (Index(a, av) && Index(b, bv)) {
        recurse(av, bv);
        return;
    }
    auto before = VisualScriptJson::Dump(a), after = VisualScriptJson::Dump(b);
    if (before.size() > 256)
        before = before.substr(0, 256) + "...";
    if (after.size() > 256)
        after = after.substr(0, 256) + "...";
    changes.push_back({path, before, after});
}
std::string MergeIdentity(const J& v) {
    if (v.type == J::Type::String)
        return "=" + v.string; // Lists of names, such as the scene order.
    if (v.type != J::Type::Object)
        return {};
    for (const auto* key : {"authoringId", "prefabObjectId", "prefabComponentId", "guid", "id"}) {
        const auto* f = v.Find(key);
        if (f && f->type == J::Type::String && !f->string.empty())
            return f->string;
        if (f && f->type == J::Type::Number)
            return VisualScriptJson::Dump(*f);
    }
    return {};
}
bool MergeIndex(const J& v, std::map<std::string, const J*>& values) {
    if (v.type != J::Type::Array)
        return false;
    for (const auto& f : v.array) {
        auto id = MergeIdentity(f);
        if (id.empty() || !values.emplace(id, &f).second)
            return false;
    }
    return true;
}
class DocumentMerger {
public:
    std::vector<std::string> conflicts;
    // present is false when the merged result is that the value does not exist.
    void Merge(const J* base, const J* ours, const J* theirs, const std::string& path, const std::string& key,
               J& out, bool& present) {
        present = true;
        const auto same = [](const J* a, const J* b) {
            if (a == nullptr || b == nullptr)
                return a == b;
            return VisualScriptJson::Dump(*a) == VisualScriptJson::Dump(*b);
        };
        const auto take = [&](const J* value) {
            present = value != nullptr;
            if (value != nullptr)
                out = *value;
        };
        if (same(ours, theirs) || same(base, theirs))
            return take(ours);
        if (same(base, ours))
            return take(theirs);
        // Both sides reordering is harmless: the loader only uses this to sort siblings.
        if (key == "siblingOrder" && ours != nullptr)
            return take(ours);
        if (ours != nullptr && theirs != nullptr) {
            if (ours->type == J::Type::Object && theirs->type == J::Type::Object &&
                (base == nullptr || base->type == J::Type::Object))
                return MergeObjects(base, *ours, *theirs, path, out);
            std::map<std::string, const J*> b, o, t;
            if (MergeIndex(*ours, o) && MergeIndex(*theirs, t) && (base == nullptr || MergeIndex(*base, b)))
                return MergeArrays(b, *ours, o, *theirs, t, path, out);
        }
        conflicts.push_back(path + ": 両方が違う内容に変更しました。");
        present = false;
    }

private:
    void MergeObjects(const J* base, const J& ours, const J& theirs, const std::string& path, J& out) {
        out = TeamWorkspace::Object();
        std::set<std::string> keys;
        for (const auto* source : {base, &ours, &theirs})
            if (source != nullptr)
                for (const auto& [k, v] : source->object) {
                    (void)v;
                    keys.insert(k);
                }
        const auto find = [](const J* source, const std::string& k) -> const J* {
            if (source == nullptr)
                return nullptr;
            const auto it = source->object.find(k);
            return it == source->object.end() ? nullptr : &it->second;
        };
        for (const auto& k : keys) {
            J merged;
            bool present = false;
            Merge(find(base, k), find(&ours, k), find(&theirs, k), path + "/" + k, k, merged, present);
            if (present)
                out.object[k] = std::move(merged);
        }
    }
    void MergeArrays(const std::map<std::string, const J*>& base, const J& ours,
                     const std::map<std::string, const J*>& oursIndex, const J& theirs,
                     const std::map<std::string, const J*>& theirsIndex, const std::string& path, J& out) {
        out = TeamWorkspace::Array();
        const auto find = [](const std::map<std::string, const J*>& index, const std::string& id) -> const J* {
            const auto it = index.find(id);
            return it == index.end() ? nullptr : it->second;
        };
        const auto add = [&](const std::string& id) {
            J merged;
            bool present = false;
            Merge(find(base, id), find(oursIndex, id), find(theirsIndex, id), path + "/" + id, {}, merged, present);
            if (present)
                out.array.push_back(std::move(merged));
        };
        // Our order, then what only they added, in their order.
        for (const auto& item : ours.array)
            add(MergeIdentity(item));
        for (const auto& item : theirs.array) {
            const auto id = MergeIdentity(item);
            if (!oursIndex.contains(id))
                add(id);
        }
    }
};
// Mistakes each side alone could not have made: both took the same free object number, or one
// removed a parent the other just attached a child to.
void CheckSceneObjects(const J& root, std::vector<std::string>& conflicts) {
    const auto* objects = root.Find("gameObjects");
    if (objects == nullptr || objects->type != J::Type::Array)
        return;
    std::map<std::string, std::string> ids;
    for (const auto& object : objects->array) {
        const auto* id = object.Find("id");
        if (id == nullptr)
            continue;
        const auto text = VisualScriptJson::Dump(*id);
        const auto name = Field(object, "name");
        const auto [existing, inserted] = ids.emplace(text, name);
        if (!inserted)
            conflicts.push_back("/gameObjects: 「" + existing->second + "」と「" + name + "」が同じID " + text +
                                " を使っています。片方のシーンで追加し直してください。");
    }
    for (const auto& object : objects->array) {
        const auto* parent = object.Find("parentId");
        if (parent != nullptr && parent->type == J::Type::Number && !ids.contains(VisualScriptJson::Dump(*parent)))
            conflicts.push_back("/gameObjects: 「" + Field(object, "name") + "」の親が削除されています。");
    }
}
} // namespace
TeamWorkspace::MergeResult TeamWorkspace::MergeDocuments(const std::string& base, const std::string& ours,
                                                         const std::string& theirs) {
    MergeResult result;
    J baseValue, oursValue, theirsValue;
    std::string error;
    if (!VisualScriptJson::JsonParser(base).Parse(baseValue, error) ||
        !VisualScriptJson::JsonParser(ours).Parse(oursValue, error) ||
        !VisualScriptJson::JsonParser(theirs).Parse(theirsValue, error)) {
        result.conflicts.push_back("JSONとして読み取れません: " + error);
        return result;
    }
    DocumentMerger merger;
    J merged;
    bool present = false;
    merger.Merge(&baseValue, &oursValue, &theirsValue, "", {}, merged, present);
    result.conflicts = std::move(merger.conflicts);
    if (result.conflicts.empty() && present) {
        CheckSceneObjects(merged, result.conflicts);
        auto text = VisualScriptJson::Dump(merged, true) + "\n";
        if (result.conflicts.empty() && Field(merged, "format") == "CG2Scene" &&
            !SceneSerializer::ValidateJson(text, error))
            result.conflicts.push_back("結合したシーンが検証を通りません: " + error);
        if (result.conflicts.empty())
            result.text = std::move(text);
    } else if (result.conflicts.empty()) {
        result.conflicts.push_back("ファイル全体が削除されています。");
    }
    return result;
}
J TeamWorkspace::Object() {
    J v;
    v.type = J::Type::Object;
    return v;
}
J TeamWorkspace::Array() {
    J v;
    v.type = J::Type::Array;
    return v;
}
J TeamWorkspace::String(const std::string& s) {
    J v;
    v.type = J::Type::String;
    v.string = s;
    return v;
}
J TeamWorkspace::Number(double n) {
    J v;
    v.type = J::Type::Number;
    v.number = n;
    return v;
}
J TeamWorkspace::Boolean(bool b) {
    J v;
    v.type = J::Type::Boolean;
    v.boolean = b;
    return v;
}
std::filesystem::path TeamWorkspace::Path(const std::string& s) {
    return std::filesystem::path(
        std::u8string(reinterpret_cast<const char8_t*>(s.data()), s.size()));
}
std::string TeamWorkspace::Text(const std::filesystem::path& p) {
    const auto s = p.generic_u8string();
    return {reinterpret_cast<const char*>(s.data()), s.size()};
}
std::string TeamWorkspace::LocalDirectory(const std::string& root) {
    return Text(Path(root) / ".local" / "Editor");
}
bool TeamWorkspace::LoadLocal(const std::string& root, J& result, std::string& error) {
    const auto file = Path(LocalDirectory(root)) / "Workspace.json";
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        result = Object();
        error.clear();
        return true;
    }
    std::string text;
    J value;
    if (!VisualScriptAuthoring::ReadText(Text(file), text, error) ||
        !VisualScriptJson::JsonParser(text).Parse(value, error))
        return false;
    const auto* version = value.Find("version");
    if (value.type != J::Type::Object || !version || version->number != 1) {
        error = "Unsupported local workspace version.";
        return false;
    }
    result = std::move(value);
    error.clear();
    return true;
}
bool TeamWorkspace::SaveLocal(const std::string& root, const J& value, std::string& error) {
    auto copy = value;
    copy.type = J::Type::Object;
    copy.object["version"] = Number(1);
    // The editor saves every two seconds; a safe write (temporary file, flush, rename) takes around
    // ten milliseconds, so the same text is not written again while the file is still there.
    static std::map<std::string, std::string> lastWritten;
    const auto path = Text(Path(LocalDirectory(root)) / "Workspace.json");
    auto text = VisualScriptJson::Dump(copy, true) + "\n";
    std::error_code ec;
    if (const auto found = lastWritten.find(path);
        found != lastWritten.end() && found->second == text && std::filesystem::is_regular_file(Path(path), ec)) {
        error.clear();
        return true;
    }
    if (!VisualScriptAuthoring::WriteText(path, text, error)) return false;
    lastWritten[path] = std::move(text);
    return true;
}
std::string TeamWorkspace::NewIdentity() {
    GUID id{};
    if (FAILED(CoCreateGuid(&id)))
        throw std::runtime_error("Cannot generate authoring GUID.");
    wchar_t text[40]{};
    StringFromGUID2(id, text, 40);
    std::string result;
    for (size_t i = 1; text[i] && text[i] != L'}'; ++i)
        result += static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
    return result;
}
std::string TeamWorkspace::SharedDocument(const std::string& text) {
    J v;
    std::string error;
    if (!VisualScriptJson::JsonParser(text).Parse(v, error))
        return text;
    Strip(v);
    return VisualScriptJson::Dump(v, true) + "\n";
}
std::string TeamWorkspace::PortablePath(const std::string& text) {
    if (text.empty())
        return text;
    auto path = Path(text);
    if (!path.is_absolute())
        return Text(path.lexically_normal());
    std::error_code ec;
    auto relative = std::filesystem::relative(path, std::filesystem::current_path(), ec);
    if (!ec && !relative.empty() && *relative.begin() == L"Resources")
        return Text(relative);
    return text;
}
std::vector<TeamWorkspace::Difference> TeamWorkspace::Compare(const std::string& before,
                                                              const std::string& after) {
    std::vector<TeamWorkspace::Difference> result;
    J a, b;
    std::string error;
    if (!VisualScriptJson::JsonParser(before).Parse(a, error) ||
        !VisualScriptJson::JsonParser(after).Parse(b, error)) {
        if (before != after)
            result.push_back({"/", "比較元または外部ファイルをJSONとして読み取れません。",
                              "生テキストを確認してください。"});
        return result;
    }
    // Embedded JSON strings are real authoring documents too.
    std::function<void(J&)> expand = [&](J& v) {
        if (v.type == J::Type::Object)
            for (auto& [key, f] : v.object) {
                if (f.type == J::Type::String && (key.ends_with("Json") || key == "settings")) {
                    J parsed;
                    std::string ignored;
                    if (VisualScriptJson::JsonParser(f.string).Parse(parsed, ignored))
                        f = std::move(parsed);
                }
                expand(f);
            }
        else if (v.type == J::Type::Array)
            for (auto& f : v.array)
                expand(f);
    };
    expand(a);
    expand(b);
    CompareValues(a, b, "", result);
    return result;
}
bool TeamWorkspace::Report::Ok() const {
    return std::none_of(issues.begin(), issues.end(),
                        [](const auto& i) { return i.severity == "error"; });
}
std::string TeamWorkspace::Report::ToJson() const {
    auto root = Object(), list = Array();
    root.object["ok"] = Boolean(Ok());
    root.object["files"] = Number(static_cast<double>(files));
    for (const auto& issue : issues) {
        auto v = Object();
        v.object = {{"severity", String(issue.severity)},
                    {"path", String(issue.path)},
                    {"message", String(issue.message)}};
        list.array.push_back(std::move(v));
    }
    root.object["issues"] = std::move(list);
    return VisualScriptJson::Dump(root, true) + "\n";
}
TeamWorkspace::Report TeamWorkspace::RegisterMissingMeta(const std::string& rootText) {
    Report report;
    const auto root = std::filesystem::absolute(Path(rootText)), resources = root / "Resources";
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (std::filesystem::recursive_directory_iterator it(resources, ec), end; it != end && !ec;
         it.increment(ec))
        if (it->is_regular_file(ec))
            files.push_back(it->path());
    if (ec)
        report.issues.push_back({"error", Text(resources), "Cannot enumerate Resources: " + ec.message()});
    std::sort(files.begin(), files.end());
    for (const auto& file : files) {
        AssetType type{};
        if (!AssetManager::DetectType(Text(file), type) ||
            std::filesystem::is_regular_file(Path(Text(file) + ".meta"), ec))
            continue;
        ++report.files;
        std::string error;
        const auto relative = Text(file.lexically_relative(root));
        if (AssetManager::CreateMissingMeta(Text(file), error))
            report.issues.push_back({"info", relative, "Created .meta."});
        else
            report.issues.push_back({"error", relative, error});
    }
    return report;
}
TeamWorkspace::Report TeamWorkspace::ValidateProject(const std::string& rootText) {
    Report report;
    const auto root = std::filesystem::absolute(Path(rootText)), resources = root / "Resources";
    const auto add = [&](const char* severity, const std::filesystem::path& p,
                         const std::string& message) {
        report.issues.push_back({severity, Text(p.lexically_relative(root)), message});
    };
    std::error_code ec;
    if (!std::filesystem::is_directory(resources, ec)) {
        add("error", resources, "Resources directory is missing.");
        return report;
    }
    if (!std::filesystem::is_regular_file(resources / "GameProject.json", ec))
        add("error", resources / "GameProject.json", "Game composition is missing.");
    std::vector<std::filesystem::path> files;
    for (std::filesystem::recursive_directory_iterator it(resources, ec), end; it != end && !ec;
         it.increment(ec))
        if (it->is_regular_file(ec))
            files.push_back(it->path());
    if (ec)
        add("error", resources, "Cannot enumerate Resources: " + ec.message());
    std::sort(files.begin(), files.end());
    std::map<std::string, std::filesystem::path> guids;
    std::map<std::string, AssetType> types;
    for (const auto& file : files)
        if (file.extension() == ".meta") {
            std::string text, error;
            J meta;
            if (!VisualScriptAuthoring::ReadText(Text(file), text, error) ||
                !VisualScriptJson::JsonParser(text).Parse(meta, error)) {
                add("error", file, error);
                continue;
            }
            const auto guid = Field(meta, "guid");
            auto asset = file;
            asset.replace_extension();
            AssetType type{};
            if (guid.empty()) {
                add("error", file, "Missing asset GUID.");
                continue;
            }
            if (!guids.emplace(guid, asset).second)
                add("error", file,
                    "Duplicate GUID also used by " + Text(guids[guid].lexically_relative(root)));
            if (!std::filesystem::is_regular_file(asset, ec))
                add("error", file, "Orphan .meta: source asset is missing.");
            if (AssetManager::DetectType(Text(asset), type)) {
                types[guid] = type;
                if (Field(meta, "type") != AssetManager::TypeName(type))
                    add("error", file, "Asset type does not match extension.");
            } else
                add("error", file, "Unsupported asset extension for .meta.");
        }
    std::function<void(const J&, const std::filesystem::path&, const std::string&)> references;
    references = [&](const J& value, const auto& file, const std::string& location) {
        if (value.type == J::Type::Object)
            for (const auto& [key, f] : value.object) {
                const auto where = location + "/" + key;
                if (f.type == J::Type::String && !f.string.empty()) {
                    if (key == "Asset" && location.ends_with("/postEffect") &&
                        (!types.contains(f.string) || (types[f.string] != AssetType::ShaderGraph &&
                                                       types[f.string] != AssetType::PostStack)))
                        add("error", file,
                            where + ": missing screen effect asset GUID " + f.string);
                    if (key.ends_with("Guid") || key.ends_with("GUID") || key == "guid" ||
                        key == "materialBasis" || key == "materialImage" || key=="eventAsset") {
                        // Instance-local bookkeeping IDs are not asset references.
                        if (key != "startupSceneGuid" && !guids.contains(f.string))
                            add("error", file, where + ": unresolved asset GUID " + f.string);
                    }
                    if (key.ends_with("Path") || key == "font" || key == "audioFile") {
                        const auto path = Path(f.string);
                        auto resolved = path.is_absolute() ? path : root / path;
                        if (path.is_absolute())
                            add("warning", file,
                                where + ": absolute path is not portable: " + f.string);
                        if (!std::filesystem::is_regular_file(resolved, ec))
                            add("error", file, where + ": missing file " + f.string);
                    }
                    if (key.ends_with("Json") || key == "graphJson") {
                        J embedded;
                        std::string error;
                        if (VisualScriptJson::JsonParser(f.string).Parse(embedded, error)) {
                            if (key == "graphJson") {
                                VisualScriptGraph graph;
                                if (!VisualScriptAuthoring::DeserializeGraph(f.string, graph,
                                                                             error))
                                    add("error", file, where + ": " + error);
                                else
                                    for (const auto& message :
                                         VisualScriptAuthoring::Validate(graph, true))
                                        add("error", file, where + ": " + message);
                            }
                            references(embedded, file, where);
                        }
                    }
                }
                if (key == "stringValue" && f.type == J::Type::String && !f.string.empty()) {
                    const auto type = Field(value, "type");
                    if ((type == "AssignMaterialAsset" || type == "PreloadMaterialTextures") &&
                        (!types.contains(f.string) || types[f.string] != AssetType::Material))
                        add("error", file, where + ": missing Material GUID " + f.string);
                    if (type == "SetUIImage" &&
                        (!types.contains(f.string) || types[f.string] != AssetType::Texture))
                        add("error", file, where + ": missing image GUID " + f.string);
                    if (type == "SpawnPrefab" &&
                        (!types.contains(f.string) || types[f.string] != AssetType::Prefab))
                        add("error", file, where + ": missing Prefab GUID " + f.string);
                    if (type == "GoToScene" &&
                        (!types.contains(f.string) || types[f.string] != AssetType::Scene))
                        add("error", file, where + ": missing scene GUID " + f.string);
                }
                references(f, file, where);
            }
        else if (value.type == J::Type::Array)
            for (size_t i = 0; i < value.array.size(); ++i)
                references(value.array[i], file, location + "/" + std::to_string(i));
    };
    for (const auto& file : files) {
        if (file.extension() == ".meta") {
            J meta; std::string text, error;
            if (VisualScriptAuthoring::ReadText(Text(file), text, error) &&
                VisualScriptJson::JsonParser(text).Parse(meta, error))
                if (const auto* config = meta.Find("modelImport")) {
                    ModelImportSettings settings;
                    if (!ModelImportSettings::Parse(VisualScriptJson::Dump(*config), settings, error))
                        add("error", file, error);
                    else {
                        for (const auto& clip : settings.clips)
                            if (!clip.sourceGuid.empty() && (!types.contains(clip.sourceGuid) || types.at(clip.sourceGuid) != AssetType::Model))
                                add("error", file, "Additional animation model GUID is unresolved: " + clip.sourceGuid);
                        for (const auto& [key, relative] : settings.textures) {
                            const auto target = (file.parent_path() / Path(relative)).lexically_normal();
                            const auto fromRoot = target.lexically_relative(resources);
                            if (fromRoot.empty() || fromRoot.is_absolute() || *fromRoot.begin() == ".." ||
                                !std::filesystem::is_regular_file(target))
                                add("error", file, "Model texture mapping is missing or outside Resources: " + key);
                        }
                    }
                }
            continue;
        }
        ++report.files;
        AssetType type{};
        const bool supported = AssetManager::DetectType(Text(file), type);
        if (supported && !std::filesystem::is_regular_file(Path(Text(file) + ".meta"), ec))
            add("error", file,
                "Asset .meta is missing. Register and commit the asset together with its .meta.");
        if (supported && type != AssetType::Scene && type != AssetType::VisualScript &&
            type != AssetType::Prefab && type != AssetType::Material &&
            type != AssetType::ShaderGraph && type != AssetType::PostStack) {
            std::ifstream binary(file, std::ios::binary);
            char prefix[43]{};
            binary.read(prefix, 42);
            if (std::string_view(prefix).starts_with("version https://git-lfs.github.com/spec/v1"))
                add("error", file, "Git LFS pointer is not downloaded. Run git lfs pull.");
        }
        const auto ext = file.extension();
        if (ext != ".json" && ext != ".prefab" && ext != ".vscript" && ext != ".material" &&
            ext != ".poststack")
            continue;
        std::string text, error;
        J value;
        if (!VisualScriptAuthoring::ReadText(Text(file), text, error) ||
            !VisualScriptJson::JsonParser(text).Parse(value, error)) {
            add("error", file, error);
            continue;
        }
        if (file.filename() == "RenderPipeline.json") {
            if (!Rendering::RenderPipeline::ValidateSettings(text, error))
                add("error", file, error);
        } else if (file.filename() == "GameProject.json" ||
                   Field(value, "format") == "CG2GameProject") {
            GameProject project;
            if (!project.LoadJson(text, error))
                add("error", file, error);
            else
                for (const auto& guid : project.GetState().sceneOrder)
                    if (!types.contains(guid) || types[guid] != AssetType::Scene)
                        add("error", file, "Scene GUID missing or wrong asset type: " + guid);
        } else if (ext == ".vscript") {
            VisualScriptGraph graph;
            if (!VisualScriptAuthoring::DeserializeGraph(text, graph, error))
                add("error", file, error);
            else
                for (const auto& message : VisualScriptAuthoring::Validate(graph, true))
                    add("error", file, message);
        } else if (value.Find("gameObjects")) {
            if (!SceneSerializer::ValidateJson(text, error))
                add("error", file, error);
            if (ext == ".prefab") {
                J model;
                if (!PrefabOverrideService::Normalize(text, "validation", model, error))
                    add("error", file, error);
            }
        }
        if (text.find("<<<<<<< ") != std::string::npos ||
            text.find(">>>>>>> ") != std::string::npos)
            add("error", file, "Unresolved merge conflict markers.");
        if(supported&&static_cast<int>(type)>=static_cast<int>(AssetType::AssetGuide)&&!Coauthor::ValidateAsset(text,AssetManager::TypeName(type),error))add("error",file,error);
        if (supported && type == AssetType::PostStack) {
            Rendering::PostStackAsset stack;
            if (!Rendering::PostStackAsset::Read(text, stack, error))
                add("error", file, error);
            else
                for (const auto& entry : stack.entries)
                    if (!types.contains(entry.graph) ||
                        types[entry.graph] != AssetType::ShaderGraph)
                        add("error", file, "Missing screen effect graph GUID: " + entry.graph);
        }
        if (supported && type == AssetType::Material) {
            MaterialAsset material;
            if (!MaterialAsset::Read(text, material, error))
                add("error", file, error);
        }
        references(value, file, "");
    }
    for (const auto& problem : Localization::Validate(resources / "Localization"))
        add("error", resources / "Localization", problem);
    return report;
}
