#include "SceneTemplates.h"

#include "AssetCatalog.h"
#include "AssetManager.h"
#include "AudioManager.h"
#include "GameplayTemplates.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "UIElementComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptGraph.h"
#include "VisualScriptParameters.h"

#include <map>
#include <stdexcept>

namespace {
using N = VisualScriptNodeType;
using Kind = SceneTemplates::Kind;

std::string Path(const std::string& folder, const std::string& file) {
    return AssetPaths::Text(AssetPaths::From(folder) / AssetPaths::From(file));
}

// A small graph built in code: one event and what it does.
struct Graph {
    VisualScriptGraph graph;
    Graph() { graph.Clear(); }
    int Add(N type) {
        const auto count = static_cast<float>(graph.GetNodes().size());
        return graph.AddNode(type, count * 280.0f, 0.0f).id;
    }
    VisualScriptNode& At(int id) { return *graph.FindNode(id); }
    void Link(int from, int fromPin, int to, int toPin) {
        std::string error;
        if (!graph.Connect(from, fromPin, to, toPin, &error)) throw std::runtime_error("ひな形のノードをつなげません: " + error);
    }
};

UIElementComponent& Text(Scene& scene, const std::string& name, const std::string& text, Vector3 position, Vector3 size, float fontSize) {
    auto* ui = scene.CreateGameObject(name).AddComponent<UIElementComponent>();
    ui->text = text;
    ui->position = position;
    ui->size = size;
    ui->fontSize = fontSize;
    ui->color = {0, 0, 0, 0};
    return *ui;
}

// A button whose click runs the nodes that fill: event first, then the action.
template <class Fill> void Button(Scene& scene, const std::string& name, const std::string& label, Vector3 position, Vector3 size, const Fill& fill) {
    auto& object = scene.CreateGameObject(name);
    auto* ui = object.AddComponent<UIElementComponent>();
    ui->kind = UIElementComponent::Kind::Button;
    ui->text = label;
    ui->clickEvent = "Click";
    ui->position = position;
    ui->size = size;
    ui->style.text.h = UITextLayout::HAlign::Center;
    ui->style.text.v = UITextLayout::VAlign::Middle;
    Graph graph;
    const int click = graph.Add(N::EventButtonClick);
    graph.At(click).stringValue = "Click";
    fill(graph, click);
    object.AddComponent<VisualScriptComponent>()->GetGraph() = graph.graph;
}

void GoTo(Scene& scene, const std::string& name, const std::string& label, Vector3 position, const std::string& target) {
    Button(scene, name, label, position, {360, 64, 0}, [&](Graph& graph, int click) {
        const int go = graph.Add(target.empty() ? N::NextScene : N::GoToScene);
        graph.At(go).stringValue = target;
        graph.Link(click, 0, go, 0);
    });
}

std::string SceneJson(Scene& scene) {
    SceneSerializer serializer;
    std::string json, error;
    if (!serializer.SerializeToString(scene, json, error) || !SceneSerializer::ValidateJson(json, error)) {
        throw std::runtime_error(error);
    }
    return json;
}

// A title screen that starts the game and opens a settings screen; the settings screen changes the
// volume and the window, and goes back. Start goes to the next scene in the game composition, so the
// title can be put in front of scenes the team already has.
void TitleAndSettings(const std::string& folder, const std::string& name, std::vector<std::pair<std::string, std::string>>& files,
                      std::map<std::string, std::string>& guids, SceneTemplates::Result& result) {
    const auto titlePath = Path(folder, name + "_Title.json");
    const auto settingsPath = Path(folder, name + "_Settings.json");
    const auto titleGuid = VisualScriptParameters::NewId(), settingsGuid = VisualScriptParameters::NewId();

    Scene title(name + " タイトル");
    Text(title, "Title", name, {0, 140, 0}, {1280, 120, 0}, 64).style.text.h = UITextLayout::HAlign::Center;
    GoTo(title, "Start", "はじめる", {460, 360, 0}, {});
    GoTo(title, "Settings", "設定", {460, 450, 0}, settingsGuid);
    Text(title, "Help", "マウスでクリック、またはパッド・キーボードで選んで決定します。", {0, 640, 0}, {1280, 40, 0}, 20).style.text.h =
        UITextLayout::HAlign::Center;

    Scene settings(name + " 設定");
    Text(settings, "Heading", "設定", {0, 60, 0}, {1280, 90, 0}, 48).style.text.h = UITextLayout::HAlign::Center;
    const auto volumeRow = [&](const std::string& label, AudioBus bus, float y) {
        Text(settings, label, label, {200, y, 0}, {260, 56, 0}, 28);
        const float values[] = {0.0f, 0.5f, 1.0f};
        const char* names[] = {"0%", "50%", "100%"};
        for (int i = 0; i < 3; ++i) {
            Button(settings, label + " " + names[i], names[i], {480.0f + i * 200.0f, y, 0}, {180, 56, 0}, [&](Graph& graph, int click) {
                const int set = graph.Add(N::SetBusVolume);
                graph.At(set).key = static_cast<int>(bus);
                graph.At(set).floatValue = values[i];
                graph.Link(click, 0, set, 0);
            });
        }
    };
    volumeRow("BGM", AudioBus::Music, 200);
    volumeRow("効果音", AudioBus::Effects, 280);
    volumeRow("ボイス", AudioBus::Voice, 360);
    Text(settings, "Screen", "画面", {200, 440, 0}, {260, 56, 0}, 28);
    for (int i = 0; i < 2; ++i) {
        Button(settings, i == 0 ? "Fullscreen" : "Window", i == 0 ? "全画面" : "ウィンドウ", {480.0f + i * 300.0f, 440, 0}, {280, 56, 0},
               [&](Graph& graph, int click) {
                   const int set = graph.Add(N::SetFullscreen);
                   graph.At(set).boolValue = i == 0;
                   graph.Link(click, 0, set, 0);
               });
    }
    GoTo(settings, "Back", "戻る", {460, 560, 0}, titleGuid);
    Text(settings, "Note", "ここで作った画面は、ふつうのUIとノードです。項目を増やしたいときはボタンを複製して、ノードの値を変えてください。",
         {0, 650, 0}, {1280, 40, 0}, 18)
        .style.text.h = UITextLayout::HAlign::Center;

    files.emplace_back(titlePath, SceneJson(title));
    files.emplace_back(settingsPath, SceneJson(settings));
    guids[titlePath] = titleGuid;
    guids[settingsPath] = settingsGuid;
    result.scenes.push_back({titlePath, titleGuid, true});
    result.scenes.push_back({settingsPath, settingsGuid, false});
}
} // namespace

const std::vector<SceneTemplates::Info>& SceneTemplates::List() {
    static const std::vector<Info> list{
        {Kind::TopDown2D, "2D見下ろし", "上から見た2Dのキャラクターを、WASDかスティックで動かせるシーン。床と壁とカメラ付き。"},
        {Kind::Platformer2D, "2D横スクロール", "ジャンプとダッシュができる横スクロールのシーン。床とカメラ付き。"},
        {Kind::Action3D, "3Dアクション", "後ろから見る3Dのキャラクターを、移動・ジャンプ・ダッシュで動かせるシーン。床とカメラ付き。"},
        {Kind::FirstPerson3D, "3D一人称", "自分の目線で歩き回れるシーン。ゲームビューをクリックするとマウスで見回せます。"},
        {Kind::TitleAndSettings, "タイトル画面と設定画面",
         "「はじめる」「設定」ボタンのあるタイトルと、音量・画面を切り替える設定画面の2つ。タイトルはゲーム構成の先頭に入り、「はじめる」で次のシーンへ進みます。"},
    };
    return list;
}

bool SceneTemplates::Build(AssetManager& assets, Kind kind, const std::string& folder, const std::string& name, Result& result,
                           std::string& error) {
    result = {};
    if (name.empty() || name.find_first_of("\\/:*?\"<>|") != std::string::npos) {
        error = "名前に使えない文字があります（\\ / : * ? \" < > |）。";
        return false;
    }
    try {
        if (kind == Kind::TitleAndSettings) {
            std::vector<std::pair<std::string, std::string>> files;
            std::map<std::string, std::string> guids;
            TitleAndSettings(folder, name, files, guids, result);
            if (!AssetFileOperations::PlanCreate(assets, files, result.plan, error, guids)) return false;
            result.plan.label = "シーンのひな形を作成: タイトル画面と設定画面";
            return true;
        }
        // The play templates are the controller templates' test scenes: player, floor, camera, help text.
        GameplayTemplates::Options options;
        options.kind = kind == Kind::TopDown2D      ? PlayerControls::Kind::TopDown2D
                       : kind == Kind::Platformer2D ? PlayerControls::Kind::Platformer2D
                       : kind == Kind::Action3D     ? PlayerControls::Kind::Movement3D
                                                    : PlayerControls::Kind::FirstPerson3D;
        GameplayTemplates::ApplyKindDefaults(options);
        options.name = name;
        if (!GameplayTemplates::PreviewTestScene(assets, folder, options, result.plan, error)) return false;
        // The GUID is given when the plan is applied; the editor reads it back by path.
        result.scenes.push_back({Path(folder, name + "_Test.json"), {}, false});
        result.plan.label = std::string("シーンのひな形を作成: ") + PlayerControls::Name(options.kind);
        return true;
    } catch (const std::exception& exception) {
        error = exception.what();
        return false;
    }
}
