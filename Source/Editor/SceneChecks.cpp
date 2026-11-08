#include "SceneChecks.h"

#include "CameraComponent.h"
#include "ColliderComponent.h"
#include "GameObject.h"
#include "ModelRendererComponent.h"
#include "PrimitiveRendererComponent.h"
#include "PlayerCameraRig.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SpriteRendererComponent.h"
#include "UIElementComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptGraph.h"

#include <algorithm>
#include <filesystem>

namespace {
using Diagnostics::Severity;
using N = VisualScriptNodeType;

std::filesystem::path Utf8Path(const std::string& text) {
    return std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(text.data()), text.size()));
}

bool FileExists(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_regular_file(Utf8Path(path), ec);
}

bool Exists(const SceneChecks::Options& options, const std::string& path) {
    return options.fileExists ? options.fileExists(path) : FileExists(path);
}

bool IsSoundFile(const std::string& path) {
    auto extension = Utf8Path(path).extension().u8string();
    for (auto& c : extension) {
        if (c >= u8'A' && c <= u8'Z') c = static_cast<char8_t>(c - u8'A' + u8'a');
    }
    return extension == u8".wav" || extension == u8".ogg" || extension == u8".mp3";
}

struct Context {
    const SceneChecks::Options& options;
    std::vector<SceneChecks::Issue>& issues;
    const GameObject* object = nullptr;

    void Add(Severity severity, std::string key, std::string title, std::string hint, const std::string& graphId = {}, int node = 0) {
        SceneChecks::Issue issue;
        issue.severity = severity;
        issue.objectId = object != nullptr ? object->GetId() : 0;
        issue.objectName = object != nullptr ? object->GetName() : std::string{};
        issue.key = std::move(key);
        issue.title = std::move(title);
        issue.hint = std::move(hint);
        issue.graphId = graphId;
        issue.nodeId = node;
        issues.push_back(std::move(issue));
    }
    void Guid(const std::string& guid, const char* what, const char* key) {
        if (guid.empty() || !options.assetExists || options.assetExists(guid)) return;
        Add(Severity::Error, key, std::string(what) + "のファイルが見つかりません（GUID " + guid + "）",
            "ファイルを消したか、.metaファイルを付けずに移動した可能性があります。インスペクターで選び直してください。");
    }
};

// Calls visit for every node in the graph, its behaviors and its functions, with the graph's ID.
template <class Visit> void EachNode(const VisualScriptGraph& graph, const Visit& visit) {
    for (const auto& node : graph.GetNodes()) visit(graph.GetGraphId(), node);
    for (const auto& behavior : graph.GetBehaviors()) EachNode(behavior.graph, visit);
    for (const auto& function : graph.GetFunctions()) EachNode(function.graph, visit);
}

bool IsCollisionEvent(N type) {
    return type == N::EventCollisionEnter || type == N::EventCollisionStay || type == N::EventCollisionExit;
}
} // namespace

std::vector<SceneChecks::Issue> SceneChecks::Run(const Scene& scene, const Options& options) {
    std::vector<Issue> issues;
    Context context{options, issues};
    size_t cameras = 0, drawn = 0;
    for (const auto& owned : scene.GetGameObjects()) {
        const GameObject& object = *owned;
        if (object.IsPendingDestroy()) continue;
        context.object = &object;
        const auto* collider = object.GetComponent<ColliderComponent>();
        if (object.GetComponent<CameraComponent>() != nullptr) ++cameras;
        if (const auto* model = object.GetComponent<ModelRendererComponent>()) {
            ++drawn;
            context.Guid(model->GetModelGuid(), "モデル", "model-missing");
        }
        if (const auto* sprite = object.GetComponent<SpriteRendererComponent>()) {
            ++drawn;
            context.Guid(sprite->GetTextureGuid(), "画像", "sprite-image-missing");
        }
        if (object.GetComponent<PrimitiveRendererComponent>() != nullptr) ++drawn;
        if (object.GetComponent<RigidbodyComponent>() != nullptr && collider == nullptr) {
            context.Add(Severity::Warning, "rigidbody-without-collider", "Rigidbodyがありますが、Colliderがありません",
                        "このままだと床をすり抜けて落ち続けます。インスペクターの「コンポーネント種類」でコライダーを選んで、「コンポーネントを追加」を押してください。");
        }
        if (const auto* ui = object.GetComponent<UIElementComponent>()) {
            context.Guid(ui->style.image.guid, "UIの画像", "ui-image-missing");
            context.Guid(ui->style.gauge.fill.guid, "ゲージの画像", "ui-image-missing");
            for (const auto& state : ui->style.button.states) context.Guid(state.imageGuid, "ボタンの画像", "ui-image-missing");
            for (const auto* sound : {&ui->style.button.hoverSoundPath, &ui->style.button.clickSoundPath}) {
                if (options.checkFiles && !sound->empty() && !Exists(options, *sound)) {
                    context.Add(Severity::Warning, "sound-missing", "ボタンの音声ファイルが見つかりません: " + *sound,
                                "ファイル名と置き場所を確認するか、インスペクターで選び直してください。");
                }
            }
        }
        for (const auto& component : object.GetComponents()) {
            const auto* script = dynamic_cast<const VisualScriptComponent*>(component.get());
            if (script == nullptr) continue;
            if (options.checkFiles && !script->GetScriptPath().empty() && !Exists(options, script->GetScriptPath())) {
                context.Add(Severity::Error, "script-file-missing", "スクリプトのファイルが見つかりません: " + script->GetScriptPath(),
                            "ファイルを消したか、名前を変えた可能性があります。エディターの中の内容は残っているので、別名で保存し直せます。");
            }
            bool collisionReported = false;
            EachNode(script->GetGraph(), [&](const std::string& graphId, const VisualScriptNode& node) {
                if (IsCollisionEvent(node.type) && collider == nullptr && !collisionReported) {
                    collisionReported = true;
                    context.Add(Severity::Warning, "collision-without-collider", "当たったときのイベントがありますが、Colliderが付いていません",
                                "Colliderがないと、ぶつかってもこのイベントは起きません。インスペクターの「コンポーネント種類」でコライダーを選んで、「コンポーネントを追加」を押してください。",
                                graphId, node.id);
                }
                if (node.type == N::PlayAudio && node.stringValue.empty()) {
                    context.Add(Severity::Warning, "sound-not-chosen", "鳴らす音声が選ばれていません",
                                "ノードの音声の欄で、鳴らすファイルを選んでください。", graphId, node.id);
                } else if (options.checkFiles && IsSoundFile(node.stringValue) && !Exists(options, node.stringValue)) {
                    context.Add(Severity::Warning, "sound-missing", "音声ファイルが見つかりません: " + node.stringValue,
                                "ファイル名と置き場所を確認するか、ノードで選び直してください。", graphId, node.id);
                }
            });
        }
    }
    context.object = nullptr;
    if (cameras == 0 && drawn > 0) {
        context.Add(Severity::Warning, "no-camera", "シーンにカメラがありません",
                    "再生してもゲームビューに何も映りません。カメラの部品（Camera）を付けたオブジェクトを1つ置いてください。");
    } else if (cameras > 1) {
        context.Add(Severity::Error, "many-cameras", "カメラが2つ以上あります",
                    "シーンに置けるカメラは1つです。保存すると読み込めなくなるので、余分なカメラを消してください。");
    }
    // Errors first, then by object, so the list reads in a steady order while editing.
    std::stable_sort(issues.begin(), issues.end(), [](const Issue& a, const Issue& b) {
        return a.severity != b.severity ? a.severity > b.severity : a.objectId < b.objectId;
    });
    return issues;
}

std::map<uint64_t, Diagnostics::Severity> SceneChecks::WorstByObject(const std::vector<Issue>& issues) {
    std::map<uint64_t, Diagnostics::Severity> worst;
    for (const auto& issue : issues) {
        if (issue.objectId == 0) continue;
        auto [it, added] = worst.emplace(issue.objectId, issue.severity);
        if (!added && issue.severity > it->second) it->second = issue.severity;
    }
    return worst;
}

std::vector<std::string> SceneChecks::UsesOf(const Scene& scene, uint64_t objectId) {
    std::vector<std::string> uses;
    const auto* target = scene.FindGameObject(objectId);
    if (target == nullptr) return uses;
    // Deleting removes the children too, so they are part of what goes away.
    std::map<uint64_t, std::string> removed;
    std::vector<const GameObject*> open{target};
    while (!open.empty()) {
        const auto* object = open.back();
        open.pop_back();
        removed[object->GetId()] = object->GetName();
        for (const auto* child : object->GetChildren()) open.push_back(child);
    }
    for (const auto& owned : scene.GetGameObjects()) {
        const GameObject& object = *owned;
        if (object.IsPendingDestroy() || removed.contains(object.GetId())) continue;
        const std::string who = "「" + object.GetName() + "」";
        for (const auto& component : object.GetComponents()) {
            if (const auto* script = dynamic_cast<const VisualScriptComponent*>(component.get())) {
                for (const auto& [name, id] : script->GetObjectReferences()) {
                    if (const auto found = removed.find(id); found != removed.end()) {
                        uses.push_back(who + "のスクリプトの「" + name + "」が「" + found->second + "」を指しています");
                    }
                }
                EachNode(script->GetGraph(), [&](const std::string&, const VisualScriptNode& node) {
                    if (node.type != N::FindGameObject) return;
                    for (const auto& [id, name] : removed) {
                        if (!name.empty() && node.stringValue == name) {
                            uses.push_back(who + "のスクリプトが「" + name + "」を名前で探しています（ノード#" + std::to_string(node.id) + "）");
                        }
                    }
                });
            }
            if (const auto* rig = dynamic_cast<const PlayerCameraRig*>(component.get())) {
                for (const auto id : {rig->targetId, rig->cameraId, rig->visualId}) {
                    if (const auto found = removed.find(id); found != removed.end()) {
                        uses.push_back(who + "のプレイヤーカメラが「" + found->second + "」を使っています");
                    }
                }
            }
        }
    }
    std::sort(uses.begin(), uses.end());
    uses.erase(std::unique(uses.begin(), uses.end()), uses.end());
    return uses;
}
