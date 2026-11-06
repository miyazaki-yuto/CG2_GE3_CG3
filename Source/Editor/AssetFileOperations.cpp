#include "AssetFileOperations.h"
#include "ModelImport.h"
#include "VisualScriptParameters.h"
#include "CoauthorData.h"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include "AssetCatalog.h"
#include "VisualScriptJson.h"
#include "VisualScriptAuthoring.h"
#include "AssetReferenceMigration.h"
#include "SceneSerializer.h"
#include <algorithm>
#include <fstream>
#include <iomanip>
#include <set>
#include <sstream>
namespace {
using P = std::filesystem::path;
using J = VisualScriptJson::JsonValue;
std::string Read(const P& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}
bool Write(const P& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(data.data(), static_cast<std::streamsize>(data.size()));
    out.flush();
    return static_cast<bool>(out);
}
bool Exists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(AssetPaths::From(path), ec);
}
std::string Extension(const P& path) {
    auto value = AssetPaths::Text(path.extension());
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}
std::string Uri(std::string text) {
    std::string result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size()) {
            char* end = nullptr;
            const auto part = text.substr(i + 1, 2);
            const auto code = std::strtol(part.c_str(), &end, 16);
            if (end == part.c_str() + 2) {
                result += static_cast<char>(code);
                i += 2;
                continue;
            }
        }
        result += text[i];
    }
    return result;
}
void Dependencies(const P& path, std::set<P>& result) {
    if (!result.insert(std::filesystem::weakly_canonical(path)).second)
        return;
    const auto ext = Extension(path);
    if (ext == ".fbx") {
        ModelImportSettings settings; std::string error;
        std::vector<ModelImportService::Texture> textures;
        if (!ModelImportService::LoadSettings(AssetPaths::Text(path), settings, error) ||
            !ModelImportService::Textures(AssetPaths::Text(path), settings, textures, error))
            throw std::runtime_error(error);
        for (const auto& image : textures) if (!image.embedded) {
            if (!std::filesystem::is_regular_file(AssetPaths::From(image.path)))
                throw std::runtime_error("FBXの参照画像が見つかりません: " + image.original);
            Dependencies(AssetPaths::From(image.path), result);
        }
        return;
    }
    if (ext != ".obj" && ext != ".mtl" && ext != ".gltf")
        return;
    const auto add = [&](const std::string& name) {
        if (name.empty() || name.starts_with("data:") || name[0] == '*')
            return;
        auto child = AssetPaths::From(Uri(name));
        if (child.is_absolute())
            throw std::runtime_error("依存ファイルに絶対パスがあります。モデル側で相対パスにしてか"
                                     "ら取り込んでください: " +
                                     name);
        child = (path.parent_path() / child).lexically_normal();
        if (!std::filesystem::is_regular_file(child))
            throw std::runtime_error("依存ファイルが見つかりません: " + AssetPaths::Text(child));
        Dependencies(child, result);
    };
    if (ext == ".gltf") {
        J json;
        std::string error;
        if (!VisualScriptJson::JsonParser(Read(path)).Parse(json, error))
            throw std::runtime_error(error);
        for (const auto* field : {"buffers", "images"})
            if (const auto* entries = json.Find(field))
                for (const auto& entry : entries->array)
                    if (const auto* uri = entry.Find("uri"))
                        add(uri->string);
    } else {
        std::istringstream input(Read(path));
        std::string line;
        while (std::getline(input, line)) {
            std::istringstream parts(line);
            std::string command;
            parts >> command;
            if ((ext == ".obj" && command == "mtllib") ||
                (ext == ".mtl" && (command.starts_with("map_") || command == "bump" ||
                                   command == "norm" || command == "disp" || command == "decal"))) {
                std::string rest;
                std::getline(parts, rest);
                const auto first = rest.find_first_not_of(" \t\r");
                if (first == std::string::npos)
                    continue;
                rest = rest.substr(first);
                while (!rest.empty() && std::isspace(static_cast<unsigned char>(rest.back())))
                    rest.pop_back();
                if (rest.size() > 1 && rest.front() == '"' && rest.back() == '"')
                    rest = rest.substr(1, rest.size() - 2);
                if (std::filesystem::exists(path.parent_path() / AssetPaths::From(rest)))
                    add(rest);
                else if (ext == ".obj") {
                    std::istringstream names(rest);
                    std::string name;
                    while (names >> std::quoted(name))
                        add(name);
                } else {
                    bool found = false;
                    for (size_t start = 0; start < rest.size();) {
                        const auto suffix = rest.substr(start);
                        if (std::filesystem::exists(path.parent_path() /
                                                    AssetPaths::From(suffix))) {
                            add(suffix);
                            found = true;
                            break;
                        }
                        const auto next = rest.find(' ', start);
                        if (next == std::string::npos)
                            break;
                        start = rest.find_first_not_of(' ', next);
                        if (start == std::string::npos)
                            break;
                    }
                    if (!found)
                        throw std::runtime_error("MTLの依存画像が見つかりません: " + rest);
                }
            }
        }
    }
}
void AddFile(AssetFileOperations::Plan& plan, const P& source, const P& destination, bool copy) {
    AssetFileOperations::File f;
    f.source = AssetPaths::Text(source);
    f.destination = AssetPaths::Text(destination);
    f.copy = copy;
    f.revision = AssetFileOperations::FileRevision(f.source);
    if (f.revision.empty())
        throw std::runtime_error("ファイルを読み取れません: " + f.source);
    plan.files.push_back(std::move(f));
}
void ValidatePlan(AssetManager& assets, AssetFileOperations::Plan& plan) {
    std::set<std::string> destinations, metadataIds;
    for (const auto& file : plan.files) {
        if (!AssetPaths::Inside(assets.GetAssetRootDirectory(), file.destination))
            throw std::runtime_error("移動・取り込み先はResources内にしてください。");
        if (!destinations.insert(AssetPaths::Key(file.destination)).second)
            throw std::runtime_error("出力先が重複しています。");
        if (!file.replace && Exists(file.destination))
            throw std::runtime_error("同じ名前のファイルが存在します: " + file.destination);
        if (Extension(AssetPaths::From(file.destination)) == ".meta") {
            J meta;
            std::string error;
            if (!VisualScriptJson::JsonParser(file.inlineData.empty()?Read(AssetPaths::From(file.source)):file.inlineData)
                     .Parse(meta, error))
                throw std::runtime_error(error);
            if (const auto* id = meta.Find("guid")) {
                if (!metadataIds.insert(id->string).second)
                    throw std::runtime_error("取り込み元のGUIDが重複しています。");
                if (const auto* existing = assets.FindAsset(id->string);
                    existing && !file.replace &&
                    (file.copy ||
                     AssetPaths::Key(existing->filePath) !=
                         AssetPaths::Key(file.source.substr(0, file.source.size() - 5))))
                    throw std::runtime_error("取り込み元のGUIDが既存アセットと重複しています: " +
                                             id->string);
            }
        }
    }
    plan.valid = true;
}
void EnsureParents(AssetFileOperations::Plan& plan, const P& destination) {
    std::vector<P> missing;
    auto parent = destination.parent_path();
    while (!parent.empty() && !std::filesystem::exists(parent)) {
        missing.push_back(parent);
        parent = parent.parent_path();
    }
    for (auto it = missing.rbegin(); it != missing.rend(); ++it) {
        std::filesystem::create_directory(*it);
        plan.createdDirectories.push_back(AssetPaths::Text(*it));
    }
}
bool CheckScope(const AssetFileOperations::Plan& plan, AssetManager& assets, std::string& error) {
    const auto& root = assets.GetAssetRootDirectory();
    for (const auto& file : plan.files)
        if (!AssetPaths::Inside(root, file.destination) ||
            (!file.copy && !AssetPaths::Inside(root, file.source))) {
            error = "操作対象がResourcesの外を参照しています。";
            return false;
        }
    for (const auto* directories :
         {&plan.createdDirectories, &plan.sourceDirectories, &plan.targetDirectories})
        for (const auto& path : *directories)
            if (!AssetPaths::Inside(root, path)) {
                error = "対象フォルダーがResourcesの外を参照しています。";
                return false;
            }
    return true;
}
bool CheckForward(const AssetFileOperations::Plan& plan, std::string& error) {
    if (!plan.valid) {
        error = "操作のプレビューがありません。";
        return false;
    }
    for (const auto& f : plan.files) {
        if (!f.replace && Exists(f.destination)) {
            error = "プレビュー後に出力先が作成されました: " + f.destination;
            return false;
        }
        if (!f.source.empty() && AssetFileOperations::FileRevision(f.source) != f.revision) {
            error = "プレビュー後に元ファイルが変更されました: " + f.source;
            return false;
        }
    }
    return true;
}
void Rollback(const AssetFileOperations::Plan& plan, size_t count) {
    std::error_code ec;
    while (count) {
        const auto& f = plan.files[--count];
        if (f.replace) {
            std::string ignored;
            VisualScriptAuthoring::WriteText(f.destination, f.beforeData, ignored);
        } else if (f.copy)
            std::filesystem::remove(AssetPaths::From(f.destination), ec);
        else {
            if (!f.beforeData.empty()) {
                std::string ignored;
                VisualScriptAuthoring::WriteText(f.destination, f.beforeData, ignored);
            }
            std::filesystem::rename(AssetPaths::From(f.destination), AssetPaths::From(f.source),
                                    ec);
        }
    }
    for (auto it = plan.createdDirectories.rbegin(); it != plan.createdDirectories.rend(); ++it)
        std::filesystem::remove(AssetPaths::From(*it), ec);
}
void ValidateReferences(const J& value, AssetManager& assets) {
    if (value.type == J::Type::Array) {
        for (const auto& child : value.array)
            ValidateReferences(child, assets);
        return;
    }
    if (value.type != J::Type::Object)
        return;
    if (const auto* type = value.Find("type"); type && type->type == J::Type::String) {
        for (const auto* name : {"modelGuid", "textureGuid", "fallbackTextureGuid", "prefabGuid",
                                 "scriptGuid", "fontGuid"})
            if (const auto* guid = value.Find(name); guid && guid->type == J::Type::String &&
                                                     !guid->string.empty() &&
                                                     !assets.FindAsset(guid->string))
                throw std::runtime_error(std::string("取り込み元の参照先が含まれていません: ") +
                                         name + " " + guid->string +
                                         "。関連素材と.metaを含むフォルダーを取り込んでください。");
        if (type->string == "VisualScript") {
            const auto* guid = value.Find("scriptGuid");
            const auto* path = value.Find("scriptPath");
            const auto* embedded=value.Find("graphJson");
            if ((!guid || guid->string.empty()) && (!path || !Exists(path->string)) && (!embedded||embedded->type!=J::Type::String))
                throw std::runtime_error(
                    "参照するVisual "
                    "Scriptがありません。GUID参照と関連素材を含むフォルダーを取り込んでください。");
        }
    }
    for (const auto& [key, child] : value.object) {
        (void)key;
        if (child.type == J::Type::Object || child.type == J::Type::Array)
            ValidateReferences(child, assets);
    }
}
void AddReferenceUpdates(AssetManager& assets, AssetFileOperations::Plan& plan) {
    std::vector<AssetPathChange> changes;
    for (const auto& file : plan.files)
        if (!file.copy && Extension(AssetPaths::From(file.source)) == ".vscript") {
            const auto guid = assets.FindGuidByPath(file.source);
            if (guid.empty())
                throw std::runtime_error("Visual Scriptを登録してから移動してください。");
            changes.push_back({guid, file.source, file.destination});
        }
    if (changes.empty())
        return;
    std::vector<P> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(
             AssetPaths::From(assets.GetAssetRootDirectory())))
        if (entry.is_regular_file() && !entry.is_symlink()) {
            const auto ext = Extension(entry.path());
            if (ext == ".json" || ext == ".prefab")
                files.push_back(entry.path());
        }
    for (const auto& path : files) {
        const auto before = Read(path), after = AssetReferenceMigration::Rewrite(before, changes);
        if (before == after)
            continue;
        auto found = std::find_if(plan.files.begin(), plan.files.end(), [&](const auto& f) {
            return AssetPaths::Key(f.source) == AssetPaths::Key(AssetPaths::Text(path));
        });
        if (found != plan.files.end()) {
            found->inlineData = after;
            found->beforeData = before;
        } else {
            AssetFileOperations::File file;
            file.source = file.destination = AssetPaths::Text(path);
            file.beforeData = before;
            file.inlineData = after;
            file.revision = AssetFileOperations::FileRevision(file.source);
            file.replace = true;
            plan.files.push_back(std::move(file));
        }
        const auto meta = AssetPaths::Text(path) + ".meta";
        if (Exists(meta) && std::none_of(plan.files.begin(), plan.files.end(), [&](const auto& f) {
                return AssetPaths::Key(f.source) == AssetPaths::Key(meta);
            })) {
            AssetFileOperations::File file;
            file.source = file.destination = meta;
            file.beforeData = file.inlineData = Read(AssetPaths::From(meta));
            file.revision = AssetFileOperations::FileRevision(meta);
            file.replace = true;
            plan.files.push_back(std::move(file));
        }
    }
}

} // namespace
std::string AssetFileOperations::FileRevision(const std::string& path) {
    std::ifstream in(AssetPaths::From(path), std::ios::binary);
    if (!in)
        return {};
    uint64_t hash = 14695981039346656037ull;
    char buffer[65536];
    while (in) {
        in.read(buffer, sizeof(buffer));
        for (std::streamsize i = 0; i < in.gcount(); ++i) {
            hash ^= static_cast<unsigned char>(buffer[i]);
            hash *= 1099511628211ull;
        }
    }
    if (!in.eof())
        return {};
    std::ostringstream out;
    out << std::hex << hash;
    return out.str();
}
bool AssetFileOperations::PlanMove(AssetManager& assets, const std::string& source,
                                   const std::string& destination, Plan& plan, std::string& error) {
    plan = {};
    try {
        if (!AssetPaths::Inside(assets.GetAssetRootDirectory(), source) ||
            AssetPaths::Key(source) == AssetPaths::Key(assets.GetAssetRootDirectory()))
            throw std::runtime_error(
                "Resources内のファイルまたはサブフォルダーを選択してください。");
        const auto from = AssetPaths::From(source), to = AssetPaths::From(destination);
        if (AssetPaths::Inside(source, destination))
            throw std::runtime_error("同じ場所または自身の子へ移動できません。");
        plan.label = "アセットを移動・名前変更";
        plan.rootDestination = destination;
        if (std::filesystem::is_directory(from)) {
            if (std::filesystem::exists(to))
                throw std::runtime_error("同じ名前のフォルダーが存在します。");
            plan.sourceDirectories.push_back(source);
            plan.targetDirectories.push_back(destination);
            for (const auto& entry : std::filesystem::recursive_directory_iterator(from)) {
                if (entry.is_symlink())
                    throw std::runtime_error("リンクを含むフォルダーは移動できません。");
                if (entry.is_directory()) {
                    plan.sourceDirectories.push_back(AssetPaths::Text(entry.path()));
                    plan.targetDirectories.push_back(
                        AssetPaths::Text(to / entry.path().lexically_relative(from)));
                }
                if (entry.is_regular_file())
                    AddFile(plan, entry.path(), to / entry.path().lexically_relative(from), false);
            }
        } else {
            if (Extension(from) != Extension(to))
                throw std::runtime_error("名前変更では拡張子を維持してください。");
            AddFile(plan, from, to, false);
            if (Exists(source + ".meta"))
                AddFile(plan, AssetPaths::From(source + ".meta"),
                        AssetPaths::From(destination + ".meta"), false);
            std::set<P> deps;
            Dependencies(from, deps);
            for (const auto& dependency : deps)
                if (AssetPaths::Key(AssetPaths::Text(dependency)) != AssetPaths::Key(source)) {
                    const auto target = to.parent_path() /
                                        dependency.lexically_relative(
                                            std::filesystem::weakly_canonical(from.parent_path()));
                    if (Exists(AssetPaths::Text(target))) {
                        if (FileRevision(AssetPaths::Text(target)) !=
                            FileRevision(AssetPaths::Text(dependency)))
                            throw std::runtime_error("移動先の依存ファイルと内容が異なります。");
                    } else
                        AddFile(plan, dependency, target, true);
                }
        }
        AddReferenceUpdates(assets, plan);
        ValidatePlan(assets, plan);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        plan = {};
        error = e.what();
        return false;
    }
}
bool AssetFileOperations::PlanImport(AssetManager& assets, const std::string& source,
                                     const std::string& destinationFolder, Plan& plan,
                                     std::string& error) {
    plan = {};
    try {
        if (!AssetPaths::Inside(assets.GetAssetRootDirectory(), destinationFolder))
            throw std::runtime_error("取り込み先はResources内にしてください。");
        const auto from = std::filesystem::weakly_canonical(AssetPaths::From(source)),
                   folder = AssetPaths::From(destinationFolder);
        plan.label = "アセットを取り込み";
        if (std::filesystem::is_directory(from)) {
            if (AssetPaths::Inside(source, destinationFolder))
                throw std::runtime_error("取り込み元の中へコピーできません。");
            const auto to = folder / from.filename();
            if (std::filesystem::exists(to))
                throw std::runtime_error("同じ名前の取り込み先フォルダーが存在します。");
            plan.rootDestination = AssetPaths::Text(to);
            for (const auto& entry : std::filesystem::recursive_directory_iterator(from)) {
                if (entry.is_symlink())
                    throw std::runtime_error("リンクを含むフォルダーは取り込めません。");
                if (entry.is_regular_file())
                    AddFile(plan, entry.path(), to / entry.path().lexically_relative(from), true);
            }
        } else {
            AssetType type;
            if (!AssetManager::DetectType(source, type))
                throw std::runtime_error("対応するアセットを選択してください。");
            std::set<P> deps;
            Dependencies(from, deps);
            auto common = from.parent_path();
            for (const auto& dependency : deps)
                while (
                    !AssetPaths::Inside(AssetPaths::Text(common), AssetPaths::Text(dependency)) &&
                    !common.empty()) {
                    const auto parent = common.parent_path();
                    if (parent == common)
                        throw std::runtime_error("別ドライブにある依存ファイルは取り込めません。相"
                                                 "対配置を揃えてください。");
                    common = parent;
                }
            const auto bundle = type == AssetType::Model ? folder / from.stem() : folder;
            plan.rootDestination = AssetPaths::Text(bundle / from.lexically_relative(common));
            for (const auto& dependency : deps)
                AddFile(plan, dependency, bundle / dependency.lexically_relative(common), true);
        }
        if (plan.files.empty())
            throw std::runtime_error("取り込むファイルがありません。");
        // FBX binary references may contain author-machine paths. Resolve them
        // during preview and persist portable mappings in the new model's .meta.
        std::vector<File> metadata;
        std::map<std::string, std::string> remappedGuids;
        for (const auto& file : plan.files)
            if (Extension(AssetPaths::From(file.source)) == ".fbx") {
                J meta = VisualScriptJson::Object();
                const auto sidecar = file.source + ".meta";
                if (Exists(sidecar)) {
                    if (!VisualScriptJson::JsonParser(Read(AssetPaths::From(sidecar))).Parse(meta, error))
                        throw std::runtime_error(error);
                }
                const auto id = VisualScriptParameters::NewId();
                if (const auto* old = meta.Find("guid")) remappedGuids[old->string] = id;
                meta.object["guid"] = VisualScriptJson::String(id);
                meta.object["type"] = VisualScriptJson::String("Model");
                meta.object["fileSize"] = VisualScriptJson::Number(static_cast<double>(std::filesystem::file_size(AssetPaths::From(file.source))));
                const auto revision = VisualScriptAuthoring::TextRevision(Read(AssetPaths::From(file.source)));
                meta.object["contentHash"] = VisualScriptJson::String(revision.substr(8));
                ModelImportSettings settings;
                std::vector<ModelImportService::Texture> textures;
                if (!ModelImportService::LoadSettings(file.source, settings, error) ||
                    !ModelImportService::Textures(file.source, settings, textures, error)) throw std::runtime_error(error);
                for (const auto& texture : textures) if (!texture.embedded) {
                    const auto found = std::find_if(plan.files.begin(), plan.files.end(), [&](const auto& candidate) {
                        return AssetPaths::Key(candidate.source) == AssetPaths::Key(texture.path);
                    });
                    if (found == plan.files.end())
                        throw std::runtime_error("FBXがフォルダー外の画像を参照しています。必要画像を含む親フォルダーかFBX単体を取り込んでください: " + texture.path);
                    settings.textures[texture.key] = AssetPaths::Text(
                        AssetPaths::From(found->destination).lexically_relative(AssetPaths::From(file.destination).parent_path()));
                }
                J config; if (!VisualScriptJson::JsonParser(settings.ToJson()).Parse(config, error)) throw std::runtime_error(error);
                meta.object["modelImport"] = config;
                File output; output.destination = file.destination + ".meta"; output.copy = true;
                output.inlineData = VisualScriptJson::Dump(meta); metadata.push_back(std::move(output));
            }
        for (auto& meta : metadata) {
            J value; if (!VisualScriptJson::JsonParser(meta.inlineData).Parse(value, error)) throw std::runtime_error(error);
            if (auto settings = value.object.find("modelImport"); settings != value.object.end())
                if (auto clips = settings->second.object.find("clips"); clips != settings->second.object.end())
                    for (auto& clip : clips->second.array)
                        if (auto reference = clip.object.find("sourceGuid"); reference != clip.object.end())
                            if (const auto mapped = remappedGuids.find(reference->second.string); mapped != remappedGuids.end()) reference->second.string = mapped->second;
            meta.inlineData = VisualScriptJson::Dump(value);
            const auto existing = std::find_if(plan.files.begin(), plan.files.end(), [&](const auto& f) {
                return AssetPaths::Key(f.destination) == AssetPaths::Key(meta.destination);
            });
            if (existing != plan.files.end()) existing->inlineData = meta.inlineData;
            else plan.files.push_back(std::move(meta));
        }
        ValidatePlan(assets, plan);
        error.clear();
        return true;
    } catch (const std::exception& e) {
        plan = {};
        error = e.what();
        return false;
    }
}
bool AssetFileOperations::PlanCreate(AssetManager& assets,
                                    const std::vector<std::pair<std::string,std::string>>& files,
                                    Plan& plan, std::string& error,const std::map<std::string,std::string>& guids) {
    plan = {};
    try {
        if (files.empty()) throw std::runtime_error("作成するアセットがありません。");
        for (const auto& [path,text] : files) {
            if(Extension(AssetPaths::From(path))==".wav") {if(text.size()<12||text.substr(0,4)!="RIFF"||text.substr(8,4)!="WAVE")throw std::runtime_error("WAVヘッダーが不正です。");File file;file.destination=path;file.inlineData=text;file.copy=true;plan.files.push_back(std::move(file));continue;}
            AssetType type;
            const bool recognized = AssetManager::DetectType(path,type) || (Extension(AssetPaths::From(path))==".json" ? (type=AssetType::Scene,true) : false);
            if (text.empty() || !recognized ||
                (type != AssetType::Prefab && type != AssetType::Scene && type != AssetType::VisualScript && static_cast<int>(type)<static_cast<int>(AssetType::AssetGuide)))
                throw std::runtime_error("作成できる形式はPrefab・Scene・Visual Scriptです。");
            if ((type == AssetType::Prefab || type == AssetType::Scene) && !SceneSerializer::ValidateJson(text,error))
                throw std::runtime_error(error);
            if (type == AssetType::VisualScript) {
                VisualScriptGraph graph;
                if (!VisualScriptAuthoring::DeserializeGraph(text,graph,error)) throw std::runtime_error(error);
            }
            if(static_cast<int>(type)>=static_cast<int>(AssetType::AssetGuide)&&!Coauthor::ValidateAsset(text,AssetManager::TypeName(type),error))throw std::runtime_error(error);
            File file; file.destination = path; file.inlineData = text; file.copy = true;
            plan.files.push_back(std::move(file)); plan.rootDestination = path;
            if (Exists(path+".meta")) throw std::runtime_error("同じ名前の.metaが既にあります。");
        }
        for(const auto& [path,guid]:guids){
            const auto found=std::find_if(files.begin(),files.end(),[&](const auto& file){return file.first==path;});
            if(found==files.end()||guid.empty())throw std::runtime_error("GUIDの作成先が不正です。");
            AssetType type;if(!AssetManager::DetectType(path,type)){if(Extension(AssetPaths::From(path))==".json"&&SceneSerializer::ValidateJson(found->second,error))type=AssetType::Scene;else throw std::runtime_error("アセットの種類が不正です: "+path+" / "+error);}
            J meta=VisualScriptJson::Object();meta.object={{"guid",VisualScriptJson::String(guid)},{"type",VisualScriptJson::String(AssetManager::TypeName(type))},{"fileSize",VisualScriptJson::Number(static_cast<double>(found->second.size()))},{"contentHash",VisualScriptJson::String(VisualScriptAuthoring::TextRevision(found->second).substr(8))}};
            File file;file.destination=path+".meta";file.copy=true;file.inlineData=VisualScriptJson::Dump(meta);plan.files.push_back(std::move(file));
        }
        ValidatePlan(assets,plan); plan.label = "アセットを作成"; error.clear(); return true;
    } catch (const std::exception& failure) { plan={}; error=failure.what(); return false; }
}
bool AssetFileOperations::Apply(Plan& plan, AssetManager& assets, std::string& error) {
    if (!CheckScope(plan, assets, error) || !CheckForward(plan, error))
        return false;
    size_t done = 0;
    const auto originalCount = plan.files.size();
    try {
        for (const auto& dir : plan.targetDirectories)
            EnsureParents(plan, AssetPaths::From(dir) / "__placeholder");
        for (const auto& f : plan.files) {
            EnsureParents(plan, AssetPaths::From(f.destination));
            if (f.replace) {
                if (!VisualScriptAuthoring::WriteText(f.destination, f.inlineData, error))
                    throw std::runtime_error(error);
            } else if (f.copy) {
                const auto destination=AssetPaths::From(f.destination);
                auto staged=destination;staged+=L".cg2-create-"+std::filesystem::path(VisualScriptParameters::NewId()).wstring()+L".tmp";
                try{
                    if(f.inlineData.empty()){
                        std::filesystem::copy_file(AssetPaths::From(f.source),staged);
                        if(FileRevision(AssetPaths::Text(staged))!=f.revision)throw std::runtime_error("コピーの読み戻し検証に失敗しました。");
                    }else if(!Write(staged,f.inlineData)||Read(staged)!=f.inlineData)throw std::runtime_error("作成ファイルの読み戻し検証に失敗しました。");
                    // No replacement flag: a file created by somebody else after preview stays intact.
                    if(!MoveFileExW(staged.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH))throw std::runtime_error("保存先を確定できません。出力先の衝突や書き込み権限を確認してください。");
                }catch(...){std::error_code ignored;std::filesystem::remove(staged,ignored);throw;}
            } else {
                std::filesystem::rename(AssetPaths::From(f.source),
                                        AssetPaths::From(f.destination));
                if (!f.inlineData.empty() &&
                    !VisualScriptAuthoring::WriteText(f.destination, f.inlineData, error)) {
                    std::filesystem::rename(AssetPaths::From(f.destination),
                                            AssetPaths::From(f.source));
                    throw std::runtime_error(error);
                }
            }
            ++done;
        }
        assets.RefreshAssets();
        for (size_t i = 0; i < originalCount; ++i) {
            const auto path = plan.files[i].destination;
            AssetType type;
            if (!AssetManager::DetectType(path, type))
                continue;
            const bool hadMeta = Exists(path + ".meta");
            const auto guid = assets.Import(path, type, &error);
            if (!hadMeta && Exists(path + ".meta")) {
                File meta;
                meta.copy = true;
                meta.destination = path + ".meta";
                meta.inlineData = Read(AssetPaths::From(meta.destination));
                plan.files.push_back(std::move(meta));
                ++done;
            }
            if (guid.empty())
                throw std::runtime_error(error);
            if (AssetPaths::Key(path) == AssetPaths::Key(plan.rootDestination))
                plan.guid = guid;
        }
        for (const auto& file : plan.files)
            if (file.copy && (Extension(AssetPaths::From(file.destination)) == ".json" ||
                              Extension(AssetPaths::From(file.destination)) == ".prefab")) {
                J json;
                std::string ignored;
                if (VisualScriptJson::JsonParser(Read(AssetPaths::From(file.destination)))
                        .Parse(json, ignored)) {
                    const auto* format = json.Find("format");
                    if (format && format->string == "CG2Scene")
                        ValidateReferences(json, assets);
                }
            }
        for (auto& f : plan.files) {
            f.afterRevision = FileRevision(f.destination);
            if (f.replace)
                f.inlineData = Read(AssetPaths::From(f.destination));
        }
        std::error_code ignored;
        for (auto it = plan.sourceDirectories.rbegin(); it != plan.sourceDirectories.rend(); ++it)
            std::filesystem::remove(AssetPaths::From(*it), ignored);
        plan.applied = true;
        error.clear();
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        Rollback(plan, done);
        plan.files.resize(originalCount);
        assets.RefreshAssets();
        return false;
    }
}
bool AssetFileOperations::Undo(const Plan& plan, AssetManager& assets, std::string& error) {
    if (!CheckScope(plan, assets, error))
        return false;
    if (!plan.applied) {
        error = "取り消すファイル操作がありません。";
        return false;
    }
    for (const auto& f : plan.files) {
        if (FileRevision(f.destination) != f.afterRevision ||
            (!f.copy && !f.replace && Exists(f.source))) {
            error = "操作後にファイルが変更されています。上書きせず停止しました: " + f.destination;
            return false;
        }
    }
    std::vector<const File*> completed;
    std::vector<std::pair<P, P>> staged;
    try {
        for (const auto& directory : plan.sourceDirectories)
            std::filesystem::create_directories(AssetPaths::From(directory));
        for (auto it = plan.files.rbegin(); it != plan.files.rend(); ++it) {
            const auto& f = *it;
            if (f.replace) {
                if (!VisualScriptAuthoring::WriteText(f.destination, f.beforeData, error))
                    throw std::runtime_error(error);
            } else if (f.copy) {
                auto temp = AssetPaths::From(f.destination);
                temp += L".cg2-asset-undo";
                if (std::filesystem::exists(temp))
                    throw std::runtime_error("Undoの退避先が存在します。");
                std::filesystem::rename(AssetPaths::From(f.destination), temp);
                staged.push_back({AssetPaths::From(f.destination), temp});
            } else {
                std::filesystem::rename(AssetPaths::From(f.destination),
                                        AssetPaths::From(f.source));
                if (!f.beforeData.empty() &&
                    !VisualScriptAuthoring::WriteText(f.source, f.beforeData, error)) {
                    std::filesystem::rename(AssetPaths::From(f.source),
                                            AssetPaths::From(f.destination));
                    throw std::runtime_error(error);
                }
            }
            completed.push_back(&f);
        }
        std::error_code ec;
        for (const auto& [original, temp] : staged) {
            (void)original;
            std::filesystem::permissions(temp, std::filesystem::perms::owner_write,
                                         std::filesystem::perm_options::add, ec);
            std::filesystem::remove(temp, ec);
        }
        for (auto it = plan.createdDirectories.rbegin(); it != plan.createdDirectories.rend(); ++it)
            std::filesystem::remove(AssetPaths::From(*it), ec);
        assets.RefreshAssets();
        error.clear();
        return true;
    } catch (const std::exception& e) {
        for (auto it = completed.rbegin(); it != completed.rend(); ++it) {
            const auto& f = **it;
            std::error_code ignored;
            if (f.replace) {
                std::string message;
                VisualScriptAuthoring::WriteText(f.destination, f.inlineData, message);
            } else if (!f.copy) {
                if (!f.inlineData.empty()) {
                    std::string message;
                    VisualScriptAuthoring::WriteText(f.source, f.inlineData, message);
                }
                std::filesystem::rename(AssetPaths::From(f.source), AssetPaths::From(f.destination),
                                        ignored);
            }
        }
        for (auto it = staged.rbegin(); it != staged.rend(); ++it) {
            std::error_code ignored;
            std::filesystem::rename(it->second, it->first, ignored);
        }
        error = e.what();
        assets.RefreshAssets();
        return false;
    }
}
bool AssetFileOperations::Redo(const Plan& plan, AssetManager& assets, std::string& error) {
    auto copy = plan;
    copy.createdDirectories.clear();
    return Apply(copy, assets, error);
}
