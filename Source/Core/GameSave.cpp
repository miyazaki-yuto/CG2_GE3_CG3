#include "GameSave.h"

#include "GameObject.h"
#include "GameSession.h"
#include "Scene.h"
#include "SceneNavigator.h"
#include "TransformComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptJson.h"

#include <Windows.h>

#include <cmath>
#include <fstream>
#include <map>
#include <sstream>

namespace {
using namespace VisualScriptJson;
using Type = JsonValue::Type;
constexpr int kFormatVersion = 1;
constexpr uintmax_t kMaximumFileSize = 64u * 1024u * 1024u;

JsonValue WriteVector(const Vector3& v) {
    auto result = Array();
    result.array = {Number(v.x), Number(v.y), Number(v.z)};
    return result;
}

bool ReadVector(const JsonValue* value, Vector3& out) {
    if (value == nullptr || value->type != Type::Array || value->array.size() != 3) {
        return false;
    }
    for (const auto& item : value->array) {
        if (item.type != Type::Number || !std::isfinite(item.number)) {
            return false;
        }
    }
    out = {static_cast<float>(value->array[0].number), static_cast<float>(value->array[1].number),
           static_cast<float>(value->array[2].number)};
    return true;
}

std::string ScenePath(const Scene& scene) {
    const auto session = scene.GetGameSession();
    const auto navigation = session ? session->GetSceneNavigation() : nullptr;
    if (navigation == nullptr) {
        return {};
    }
    const auto found = navigation->paths.find(navigation->currentGuid);
    return found == navigation->paths.end() ? std::string{} : found->second;
}

std::filesystem::path FromUtf8(const std::string& text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}
} // namespace

std::string GameSave::SceneKey(const Scene& scene) {
    const auto session = scene.GetGameSession();
    const auto navigation = session ? session->GetSceneNavigation() : nullptr;
    return navigation != nullptr && !navigation->currentGuid.empty() ? navigation->currentGuid : scene.GetName();
}

std::string GameSave::CaptureObjects(const Scene& scene) {
    auto objects = Object();
    for (const auto& gameObject : scene.GetGameObjects()) {
        if (!gameObject->GetSaveState() || gameObject->IsPendingDestroy() || gameObject->GetAuthoringId().empty()) {
            continue;
        }
        const auto& transform = gameObject->GetTransform().GetLocalTransform();
        auto saved = Object();
        saved.object = {{"position", WriteVector(transform.translate)},
                        {"rotation", WriteVector(transform.rotate)},
                        {"scale", WriteVector(transform.scale)},
                        {"active", Boolean(gameObject->IsActive())}};
        if (const auto* script = gameObject->GetComponent<VisualScriptComponent>()) {
            auto variables = Object();
            for (const auto& [name, value] : script->GetRuntimeVariables()) {
                // Object references point at ids that change between runs.
                if (value.type == VisualScriptValueType::Boolean) {
                    variables.object[name] = Boolean(value.boolean);
                } else if (value.type == VisualScriptValueType::Float) {
                    variables.object[name] = Number(value.number);
                } else if (value.type == VisualScriptValueType::Vector3) {
                    variables.object[name] = WriteVector(value.vector);
                }
            }
            saved.object["variables"] = std::move(variables);
        }
        objects.object[gameObject->GetAuthoringId()] = std::move(saved);
    }
    return Dump(objects);
}

bool GameSave::ApplyObjects(Scene& scene, const std::string& json, std::string& error) {
    JsonValue root;
    if (!JsonParser(json).Parse(root, error)) {
        return false;
    }
    if (root.type != Type::Object) {
        error = "セーブのオブジェクト情報が壊れています。";
        return false;
    }
    // Nothing is changed until the whole section has been read.
    struct Change {
        GameObject* object;
        const JsonValue* saved;
        Vector3 position, rotation, scale;
    };
    std::vector<Change> changes;
    std::vector<GameObject*> removed;
    for (const auto& gameObject : scene.GetGameObjects()) {
        if (!gameObject->GetSaveState() || gameObject->IsPendingDestroy()) {
            continue;
        }
        const JsonValue* saved = root.Find(gameObject->GetAuthoringId());
        if (saved == nullptr) {
            removed.push_back(gameObject.get());
            continue;
        }
        Change change{gameObject.get(), saved};
        if (!ReadVector(saved->Find("position"), change.position) ||
            !ReadVector(saved->Find("rotation"), change.rotation) ||
            !ReadVector(saved->Find("scale"), change.scale)) {
            error = "セーブのオブジェクト情報が壊れています: " + gameObject->GetName();
            return false;
        }
        changes.push_back(change);
    }
    for (const auto& change : changes) {
        auto& transform = change.object->GetTransform().GetLocalTransform();
        transform.translate = change.position;
        transform.rotate = change.rotation;
        transform.scale = change.scale;
        if (const auto* active = change.saved->Find("active"); active && active->type == Type::Boolean) {
            change.object->SetActive(active->boolean);
        }
        auto* script = change.object->GetComponent<VisualScriptComponent>();
        const auto* variables = change.saved->Find("variables");
        if (script != nullptr && variables != nullptr && variables->type == Type::Object) {
            std::map<std::string, VisualScriptRuntime::DebugValue> values;
            for (const auto& [name, saved] : variables->object) {
                VisualScriptRuntime::DebugValue value;
                if (saved.type == Type::Boolean) {
                    value.type = VisualScriptValueType::Boolean;
                    value.boolean = saved.boolean;
                } else if (saved.type == Type::Number && std::isfinite(saved.number)) {
                    value.type = VisualScriptValueType::Float;
                    value.number = static_cast<float>(saved.number);
                } else if (ReadVector(&saved, value.vector)) {
                    value.type = VisualScriptValueType::Vector3;
                } else {
                    continue;
                }
                values.emplace(name, value);
            }
            script->RestoreSavedVariables(values);
        }
    }
    for (GameObject* object : removed) {
        scene.DestroyGameObject(object->GetId());
    }
    error.clear();
    return true;
}

void GameSave::RememberScene(const Scene& scene) {
    if (const auto session = scene.GetGameSession()) {
        session->SceneStates()[SceneKey(scene)] = CaptureObjects(scene);
    }
}

bool GameSave::RestoreScene(Scene& scene, std::string& error) {
    const auto session = scene.GetGameSession();
    if (session == nullptr) {
        return true;
    }
    const auto found = session->SceneStates().find(SceneKey(scene));
    return found == session->SceneStates().end() || ApplyObjects(scene, found->second, error);
}

bool GameSave::Save(const Scene& scene, const std::string& slot, std::string& error) {
    const auto session = scene.GetGameSession();
    if (session == nullptr) {
        error = "GameSessionが未設定です。";
        return false;
    }
    RememberScene(scene);
    auto scenes = Object();
    for (const auto& [key, json] : session->SceneStates()) {
        JsonValue parsed;
        if (!JsonParser(json).Parse(parsed, error)) {
            return false;
        }
        scenes.object[key] = std::move(parsed);
    }
    auto root = Object();
    root.object = {{"version", Number(kFormatVersion)},
                   {"scene", String(SceneKey(scene))},
                   {"scenePath", String(ScenePath(scene))},
                   {"scenes", std::move(scenes)}};
    // Written first: if this fails, the older pair of files stays usable.
    const auto file = session->SceneStateFile(slot);
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
    auto temp = file;
    temp += L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << Dump(root, true) << '\n';
        out.flush();
        if (!out.good()) {
            error = "セーブの書き込みに失敗しました。";
            out.close();
            std::filesystem::remove(temp, ec);
            return false;
        }
    }
    if (!session->Save(slot, error)) {
        std::filesystem::remove(temp, ec);
        return false;
    }
    if (!MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        error = "セーブの置き換えに失敗しました (Win32 " + std::to_string(GetLastError()) + ")。";
        std::filesystem::remove(temp, ec);
        return false;
    }
    error.clear();
    return true;
}

bool GameSave::Load(Scene& scene, const std::string& slot, std::string& error) {
    const auto session = scene.GetGameSession();
    if (session == nullptr) {
        error = "GameSessionが未設定です。";
        return false;
    }
    // Read everything first so a damaged file leaves the running game untouched.
    const auto file = session->SceneStateFile(slot);
    std::error_code ec;
    std::map<std::string, std::string> states;
    std::string savedScene, savedPath;
    const bool hasObjects = std::filesystem::is_regular_file(file, ec);
    if (hasObjects) {
        if (std::filesystem::file_size(file, ec) > kMaximumFileSize || ec) {
            error = "セーブが大きすぎます。";
            return false;
        }
        std::ifstream in(file, std::ios::binary);
        std::ostringstream buffer;
        buffer << in.rdbuf();
        JsonValue root;
        if (!JsonParser(buffer.str()).Parse(root, error)) {
            error = "セーブが壊れています: " + error;
            return false;
        }
        const auto* version = root.Find("version");
        const auto* scenes = root.Find("scenes");
        if (version == nullptr || version->type != Type::Number || version->number != kFormatVersion ||
            scenes == nullptr || scenes->type != Type::Object) {
            error = "セーブの形式が違います。";
            return false;
        }
        for (const auto& [key, value] : scenes->object) {
            states[key] = Dump(value);
        }
        if (const auto* value = root.Find("scene"); value && value->type == Type::String) {
            savedScene = value->string;
        }
        if (const auto* value = root.Find("scenePath"); value && value->type == Type::String) {
            savedPath = value->string;
        }
    }
    if (!session->Load(slot, error)) {
        return false;
    }
    if (!hasObjects) {
        return true; // A save from before object saving existed.
    }
    session->SceneStates() = std::move(states);
    if (!savedPath.empty() && savedScene != SceneKey(scene)) {
        // The new scene restores its objects when it opens.
        return session->RequestScene(savedPath, error);
    }
    return RestoreScene(scene, error);
}
