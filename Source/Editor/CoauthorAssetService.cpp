#include "CoauthorAssetService.h"
#include "AssetCatalog.h"
#include "AssetManager.h"
#include "SceneSerializer.h"
#include "VisualScriptAuthoring.h"
#include <functional>
#include <set>
using namespace VisualScriptJson;
namespace {
bool Valid(const std::string &text, AssetType type, std::string &error) {
  if (type == AssetType::VisualScript) {
    VisualScriptGraph graph;
    return graph.LoadFromJson(text, error);
  }
  if (type == AssetType::Prefab || type == AssetType::Scene)
    return SceneSerializer::ValidateJson(text, error);
  return Coauthor::ValidateAsset(text, AssetManager::TypeName(type), error);
}
} // namespace
bool CoauthorAssetService::Create(AssetManager &assets, const std::string &path,
                                  const std::string &text, std::string &guid,
                                  std::string &error) {
  AssetFileOperations::Plan plan;
  if (!AssetFileOperations::PlanCreate(assets, {{path, text}}, plan, error) ||
      !AssetFileOperations::Apply(plan, assets, error))
    return false;
  guid = assets.FindGuidByPath(path);
  return !guid.empty();
}
bool CoauthorAssetService::ReviewSave(AssetManager &assets,
                                      const std::string &guid,
                                      const std::string &base,
                                      const std::string &local, Review &review,
                                      std::string &error) {
  review = {};
  const auto *asset = assets.FindAsset(guid);
  if (!asset) {
    error = "共有アセットがありません。";
    return false;
  }
  if (!Valid(local, asset->type, error))
    return false;
  review.guid = guid;
  review.path = asset->filePath;
  review.base = base;
  review.local = local;
  if (!VisualScriptAuthoring::ReadText(review.path, review.external, error))
    return false;
  review.revision = AssetFileOperations::FileRevision(review.path);
  review.own = TeamWorkspace::Compare(base, local);
  review.incoming = TeamWorkspace::Compare(base, review.external);
  review.conflict = base != review.external && local != review.external;
  error.clear();
  return true;
}
bool CoauthorAssetService::Save(AssetManager &assets, const Review &review,
                                std::string &error) {
  const auto *record = assets.FindAsset(review.guid);
  std::string external;
  if (!record || record->filePath != review.path ||
      !VisualScriptAuthoring::ReadText(review.path, external, error) ||
      external != review.external ||
      AssetFileOperations::FileRevision(review.path) != review.revision) {
    error = "確認後に共有ファイルが変わりました。再比較してください。";
    return false;
  }
  if (review.conflict) {
    error = "外部と未保存の変更が競合しています。別名保存か外部の再読み込みを選"
            "んでください。";
    return false;
  }
  if (!Valid(review.local, record->type, error))
    return false;
  if (external == review.local) {
    error.clear();
    return true;
  }
  return VisualScriptAuthoring::WriteText(review.path, review.local, error);
}
void AssetUsageIndex::Refresh(AssetManager &assets,
                              const std::vector<Source> &live) {
  std::map<std::string, Source> sources;
  for (int i = 0; i <= static_cast<int>(AssetType::TuningPreset); ++i)
    for (const auto &record : assets.GetAssets(static_cast<AssetType>(i))) {
      const auto &guid = record.guid;
      const auto ext = record.type;
      if (ext == AssetType::Scene || ext == AssetType::Prefab ||
          ext == AssetType::VisualScript || ext == AssetType::Material ||
          ext == AssetType::AssetGuide || ext == AssetType::Event ||
          ext == AssetType::Starter || ext == AssetType::TuningPreset ||
          ext == AssetType::PostStack)
        sources[guid] = {guid, record.filePath, {}, false};
    }
  for (const auto &s : live)
    sources[s.guid.empty() ? s.path : s.guid] = s;
  std::erase_if(entries_,
                [&](const auto &e) { return !sources.contains(e.first); });
  unknown_.clear();
  for (auto &[key, source] : sources) {
    const auto revision = source.unsaved
                              ? VisualScriptAuthoring::TextRevision(source.text)
                              : AssetPaths::Stamp(source.path);
    const auto found = entries_.find(key);
    if (found != entries_.end() && found->second.revision == revision &&
        found->second.unsaved == source.unsaved)
      continue;
    std::string text = source.text, error;
    if (!source.unsaved &&
        !VisualScriptAuthoring::ReadText(source.path, text, error)) {
      unknown_[source.path] = error;
      entries_.erase(key);
      continue;
    }
    Entry entry;
    entry.path = source.path;
    entry.revision = revision;
    entry.unsaved = source.unsaved;
    try {
      auto json = Coauthor::Parse(text);
      std::function<void(const JsonValue &, std::string)> walk =
          [&](const auto &v, std::string object) {
            if (v.type == JsonValue::Type::String) {
              if (assets.FindAsset(v.string))
                entry.refs[v.string].insert(object);
              else if (!v.string.empty() && v.string.front() == '{')
                try {
                  walk(Coauthor::Parse(v.string), object);
                } catch (...) {
                };
              return;
            }
            if (v.type == JsonValue::Type::Object) {
              if (auto *id = v.Find("id"); v.Find("components") && id &&
                                           id->type == JsonValue::Type::Number)
                object = std::to_string(static_cast<uint64_t>(id->number));
              for (const auto &[name, x] : v.object)
                if (name != "customizationJson" && name != "baseline" &&
                    name != "baselineJson" && name != "authoringId" &&
                    name != "prefabObjectId" && name != "prefabComponentId")
                  walk(x, object);
            } else if (v.type == JsonValue::Type::Array)
              for (const auto &x : v.array)
                walk(x, object);
          };
      walk(json, "asset");
      entries_[key] = std::move(entry);
    } catch (const std::exception &e) {
      unknown_[source.path] = e.what();
      entries_.erase(key);
    }
  }
}
std::vector<AssetUsageIndex::Use>
AssetUsageIndex::Find(const std::string &target) const {
  std::vector<Use> uses;
  for (const auto &[key, entry] : entries_) {
    if (key == target)
      continue;
    auto direct = entry.refs.find(target);
    if (direct != entry.refs.end()) {
      uses.push_back(
          {key, entry.path, {}, direct->second.size(), entry.unsaved, false});
      continue;
    }
    std::set<std::string> seen{key};
    std::function<std::string(const Entry &, int)> via =
        [&](const Entry &current, int depth) -> std::string {
      if (depth > 32)
        return {};
      for (const auto &[guid, objects] : current.refs) {
        (void)objects;
        if (guid == target)
          return target;
        if (!seen.insert(guid).second)
          continue;
        if (auto found = entries_.find(guid); found != entries_.end())
          if (!via(found->second, depth + 1).empty())
            return guid;
      }
      return {};
    };
    auto dependency = via(entry, 0);
    if (!dependency.empty())
      uses.push_back({key, entry.path, dependency,
                      entry.refs.at(dependency).size(), entry.unsaved, true});
  }
  return uses;
}
