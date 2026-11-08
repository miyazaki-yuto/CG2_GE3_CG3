#include "PlayValueKeeper.h"

#include "VisualScriptJson.h"

#include <cmath>
#include <map>

namespace {
using Json = VisualScriptJson::JsonValue;

Json* Objects(Json& scene) {
    auto it = scene.object.find("gameObjects");
    return it != scene.object.end() && it->second.type == Json::Type::Array ? &it->second : nullptr;
}

bool IdOf(const Json& object, uint64_t& id) {
    const auto* value = object.Find("id");
    if (value == nullptr || value->type != Json::Type::Number || value->number < 0 || std::floor(value->number) != value->number) return false;
    id = static_cast<uint64_t>(value->number);
    return true;
}

std::map<uint64_t, Json*> ById(Json& objects) {
    std::map<uint64_t, Json*> result;
    for (auto& object : objects.array) {
        uint64_t id = 0;
        if (object.type == Json::Type::Object && IdOf(object, id)) result[id] = &object;
    }
    return result;
}

Json* FindComponent(Json& object, const std::string& componentId) {
    auto it = object.object.find("components");
    if (it == object.object.end() || it->second.type != Json::Type::Array) return nullptr;
    for (auto& component : it->second.array) {
        const auto* id = component.Find("prefabComponentId");
        if (id != nullptr && id->type == Json::Type::String && id->string == componentId) return &component;
    }
    return nullptr;
}
} // namespace

bool PlayValueKeeper::Merge(const std::string& playJson, const std::string& editJson, const std::set<Key>& keys, Result& result,
                            std::string& error) {
    result = {};
    Json play, edit;
    if (!VisualScriptJson::JsonParser(playJson).Parse(play, error) || !VisualScriptJson::JsonParser(editJson).Parse(edit, error)) {
        return false;
    }
    Json* playObjects = Objects(play);
    Json* editObjects = Objects(edit);
    if (playObjects == nullptr || editObjects == nullptr) {
        error = "シーンの形式を読み取れません。";
        return false;
    }
    auto playById = ById(*playObjects);
    auto editById = ById(*editObjects);
    for (const auto& key : keys) {
        const auto from = playById.find(key.first);
        const auto to = editById.find(key.first);
        if (from == playById.end() || to == editById.end()) {
            result.missing.push_back(key);
            continue;
        }
        if (key.second == kTransform) {
            const auto* transform = from->second->Find(kTransform);
            if (transform == nullptr) {
                result.missing.push_back(key);
                continue;
            }
            to->second->object[kTransform] = *transform;
            result.kept.push_back(key);
            continue;
        }
        Json* source = FindComponent(*from->second, key.second);
        Json* target = FindComponent(*to->second, key.second);
        if (source == nullptr || target == nullptr) {
            result.missing.push_back(key);
            continue;
        }
        *target = *source;
        result.kept.push_back(key);
    }
    result.json = VisualScriptJson::Dump(edit);
    error.clear();
    return true;
}
