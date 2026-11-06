#include "SceneNavigator.h"
#include "GameSession.h"
#include "Scene.h"
#include "VisualScriptComponent.h"
#include <algorithm>
#include <cctype>
#include <filesystem>

std::string SceneNavigationState::PathKey(const std::string &text) {
    std::error_code error;
    const auto path =
        std::filesystem::absolute(std::filesystem::path(std::u8string(
                                      reinterpret_cast<const char8_t *>(text.data()), text.size())),
                                  error)
            .lexically_normal()
            .generic_u8string();
    std::string key =
        error ? text : std::string(reinterpret_cast<const char *>(path.data()), path.size());
    for (char &ch : key) {
        if (ch == '\\') {
            ch = '/';
        }
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return key;
}
namespace EngineAPI {
bool SceneNavigator::GoTo(const std::string &guid, std::string &error) const {
    const auto navigation = session_.GetSceneNavigation();
    if (navigation == nullptr) {
        error = "ゲーム構成が設定されていません。";
        return false;
    }
    const auto &order = navigation->project.sceneOrder;
    if (std::find(order.begin(), order.end(), guid) == order.end()) {
        error = "指定シーンが構成にありません: " + guid;
        return false;
    }
    const auto path = navigation->paths.find(guid);
    if (path == navigation->paths.end()) {
        error = "シーンGUIDのファイルが見つかりません。";
        return false;
    }
    if (!session_.RequestScene(path->second, error)) {
        return false;
    }
    navigation->requestedGuid = guid;
    return true;
}
bool SceneNavigator::Next(std::string &error) const {
    const auto navigation = session_.GetSceneNavigation();
    if (navigation == nullptr) {
        error = "ゲーム構成が設定されていません。";
        return false;
    }
    const auto &order = navigation->project.sceneOrder;
    const auto current = std::find(order.begin(), order.end(), navigation->currentGuid);
    if (current == order.end() || current + 1 == order.end()) {
        error = "次のシーンがありません。";
        return false;
    }
    return GoTo(*(current + 1), error);
}
bool SceneNavigator::Restart(std::string &error) const {
    const auto navigation = session_.GetSceneNavigation();
    if (navigation == nullptr || navigation->currentGuid.empty()) {
        error = "現在のシーンが構成にありません。";
        return false;
    }
    return GoTo(navigation->currentGuid, error);
}
std::string SceneNavigator::Current() const {
    const auto navigation = session_.GetSceneNavigation();
    return navigation != nullptr ? navigation->currentGuid : std::string{};
}
} // namespace EngineAPI

bool SceneNavigationState::ApplyScripts(Scene &scene, const std::string &guid,
                                        std::string &error) const {
    for (const auto &object : scene.GetGameObjects()) {
        auto *script = object->GetComponent<VisualScriptComponent>();
        if (script == nullptr) {
            continue;
        }
        const auto source = scripts.find(PathKey(script->GetScriptPath()));
        if (source != scripts.end() && !script->GetGraph().LoadFromJson(source->second, error)) {
            return false;
        }
        const auto local = objectScripts.find(guid);
        if (local != objectScripts.end()) {
            const auto graph = local->second.find(object->GetId());
            if (graph != local->second.end() &&
                !script->GetGraph().LoadFromJson(graph->second, error)) {
                return false;
            }
        }
        const auto scenePoints = breakpoints.find(guid);
        if (scenePoints != breakpoints.end()) {
            const auto points = scenePoints->second.find(object->GetId());
            if (points != scenePoints->second.end()) {
                const auto old = script->GetBreakpoints();
                for (int id : old) {
                    script->SetBreakpoint(id, false);
                }
                for (int id : points->second) {
                    if (script->GetGraph().FindNode(id) != nullptr) {
                        script->SetBreakpoint(id, true);
                    }
                }
            }
        }
    }
    error.clear();
    return true;
}
