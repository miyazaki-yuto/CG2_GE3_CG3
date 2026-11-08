// Tests for the tools that help beginners: the problem list, message explanations and the checks
// that run while editing. Runs without a GPU.
#include "CameraComponent.h"
#include "ColliderComponent.h"
#include "Diagnostics.h"
#include "GameObject.h"
#include "RigidbodyComponent.h"
#include "Scene.h"
#include "SceneChecks.h"
#include "SpriteRendererComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptGraph.h"
#include "VisualScriptAuthoring.h"
#include "PlayValueKeeper.h"
#include "AssetManager.h"
#include "Graphics.h"
#include "SceneSerializer.h"
#include "SceneTemplates.h"
#include "GuideTour.h"
#include "NodeExamples.h"
#include "EditorExperience.h"
#include "AssetTrash.h"
#include "ImportRules.h"
#include "TeamGit.h"
#include "UIElementComponent.h"
#include "VisualScriptJson.h"

#include <set>

#include <crtdbg.h>

#include <chrono>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

namespace {
int failures = 0;
void Check(bool ok, const char* message) {
    if (!ok) {
        std::printf("FAILED: %s\n", message);
        std::fflush(stdout);
        ++failures;
    }
}
namespace fs = std::filesystem;
using Diagnostics::Severity;
using Diagnostics::Source;

[[maybe_unused]] std::string Utf8(const fs::path& path) {
    const auto text = path.generic_u8string();
    return std::string(reinterpret_cast<const char*>(text.data()), text.size());
}

[[maybe_unused]] void WriteFile(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

const Diagnostics::Entry* Newest(const std::vector<Diagnostics::Entry>& entries) {
    return entries.empty() ? nullptr : &entries.back();
}

// The editor calls these every frame or every half second: they must stay fast on big scenes and
// with a script that fails every frame.
void TestSpeed(const fs::path& folder) {
    using Clock = std::chrono::steady_clock;
    const auto millis = [](Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); };
    Diagnostics::Clear();
    auto start = Clock::now();
    for (int frame = 0; frame < 20000; ++frame) {
        Diagnostics::Report(Severity::Error, Source::Script, "値がありません。", Diagnostics::Place{7, "Enemy", "main", 3, "UIゲージを更新", {}});
    }
    const double repeated = millis(start);
    start = Clock::now();
    for (int frame = 0; frame < 5000; ++frame) {
        // A message with a changing value: every report is new and the list stays full.
        Diagnostics::Report(Severity::Error, Source::Script, "値が範囲外です: " + std::to_string(frame), Diagnostics::Place{7, "Enemy", "main", 3, {}, {}});
    }
    const double flood = millis(start);
    std::printf("  20000 repeated reports: %.1f ms, 5000 different reports: %.1f ms\n", repeated, flood);
    Check(repeated < 400 && flood < 1500, "reporting stays fast when a script fails every frame");
    Check(Diagnostics::Snapshot().size() == Diagnostics::kMaximumEntries, "the list stays at its limit");
    Diagnostics::Clear();

    using N = VisualScriptNodeType;
    Scene scene;
    for (int i = 0; i < 1500; ++i) {
        auto& object = scene.CreateGameObject("Object " + std::to_string(i));
        auto* script = object.AddComponent<VisualScriptComponent>();
        script->GetGraph().Clear();
        const int hit = script->GetGraph().AddNode(N::EventCollisionEnter).id;
        const int sound = script->GetGraph().AddNode(N::PlayAudio).id;
        script->GetGraph().FindNode(sound)->stringValue = Utf8(folder / "Missing.ogg");
        script->GetGraph().Connect(hit, 0, sound, 0);
    }
    SceneChecks::Options options;
    options.assetExists = [](const std::string&) { return true; };
    options.checkFiles = false;
    start = Clock::now();
    const auto quick = SceneChecks::Run(scene, options);
    const double memoryOnly = millis(start);
    options.checkFiles = true;
    start = Clock::now();
    SceneChecks::Run(scene, options);
    const double withFiles = millis(start);
    std::printf("  scene check of 1500 objects: %.1f ms, with files: %.1f ms\n", memoryOnly, withFiles);
    Check(!quick.empty() && memoryOnly < 30, "the half-second scene check stays well inside a frame");
}

// The editor asks "is this script unsaved?" several times a second. A big graph is written only
// when it may have changed, and the answer always matches the real graph.
void TestGraphJsonCache() {
    using N = VisualScriptNodeType;
    using Clock = std::chrono::steady_clock;
    VisualScriptComponent script;
    auto& graph = script.GetGraph();
    graph.Clear();
    for (int i = 0; i < 3000; ++i) graph.AddNode(i % 2 ? N::Translate : N::EventStart, static_cast<float>(i), 0);
    Check(script.GraphJson() == script.GetGraph().ToJson(), "the cached JSON is the graph's JSON");
    const VisualScriptComponent& view = script;
    auto start = Clock::now();
    for (int i = 0; i < 200; ++i) (void)view.IsGraphDirty();
    const double cached = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    std::printf("  200 unsaved checks of a 3000-node graph: %.1f ms\n", cached);
    Check(cached < 50, "asking again without changes does not write the graph again");

    // Changes through the graph handed out, through a reference kept from before, and from loading.
    script.GetGraph().FindNode(1)->x = 999;
    Check(view.GraphJson() == view.GetGraph().ToJson(), "a change through GetGraph is seen");
    auto& kept = graph; // Handed out earlier; the editor marks such edits when it finishes drawing.
    (void)view.GraphJson();
    kept.FindNode(2)->x = 555;
    script.MarkGraphChanged();
    Check(view.GraphJson() == view.GetGraph().ToJson(), "an edit through an older reference is seen once marked");
    // The graph keeps its own text. Handing it out for writing without changing anything costs a
    // comparison, not a rewrite; a copy keeps the text; a change inside a function is seen.
    VisualScriptGraph big;
    big.Clear();
    for (int i = 0; i < 3000; ++i) big.AddNode(N::Translate, static_cast<float>(i), 0);
    auto& function = big.AddFunction("Inner");
    function.graph.AddNode(N::Translate);
    const auto written = big.ToJson();
    start = Clock::now();
    for (int i = 0; i < 100; ++i) {
        (void)big.GetNodes(); // Handed out for writing, nothing changed.
        Check(big.ToJson() == written, "an untouched graph gives the same text");
    }
    const double untouched = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    std::printf("  100 hand-outs without change: %.1f ms\n", untouched);
    const VisualScriptGraph copy = big;
    Check(copy.ToJson() == written, "a copy has the same text");
    big.GetNodes()[5].floatValue = 42;
    Check(big.ToJson() != written && big.ToJson() == VisualScriptAuthoring::SerializeGraph(big, false), "a real change is written again");
    const auto beforeInner = big.ToJson();
    big.FindFunction(big.GetFunctions().front().id)->graph.GetNodes().front().x = 77;
    Check(big.ToJson() != beforeInner && big.ToJson() == VisualScriptAuthoring::SerializeGraph(big, false), "a change inside a function is seen");
    Check(copy.ToJson() == written, "changing the original leaves the copy's text alone");

    auto state = script.CaptureAuthoringState();
    state.graph.Clear();
    state.graph.AddNode(N::EventUpdate);
    Check(script.RestoreAuthoringState(state) && view.GraphJson() == view.GetGraph().ToJson(), "restoring a state is seen");
}

void TestDiagnostics() {
    Diagnostics::Clear();
    Check(Diagnostics::Snapshot().empty(), "the list starts empty");
    const auto before = Diagnostics::Revision();
    Diagnostics::Report(Severity::Error, Source::Audio, "WAV file could not be opened: Resources/Audio/BGM.wav");
    Check(Diagnostics::Revision() != before, "a report changes the revision");
    auto entries = Diagnostics::Snapshot();
    Check(entries.size() == 1 && entries[0].title == "WAVファイルを開けません: Resources/Audio/BGM.wav" && !entries[0].hint.empty() &&
              entries[0].detail == "WAV file could not be opened: Resources/Audio/BGM.wav",
          "an English message becomes a Japanese title with a next step and keeps the original");
    Diagnostics::Report(Severity::Error, Source::Audio, "WAV file could not be opened: Resources/Audio/BGM.wav");
    entries = Diagnostics::Snapshot();
    Check(entries.size() == 1 && entries[0].count == 2, "the same problem is counted, not listed twice");

    Diagnostics::Place first{10, "Player", "main", 5, "Move", {}};
    Diagnostics::Place second{11, "Enemy", "main", 5, "Move", {}};
    Diagnostics::Report(Severity::Error, Source::Script, "値がありません。", first);
    Diagnostics::Report(Severity::Error, Source::Script, "値がありません。", second);
    Diagnostics::Report(Severity::Error, Source::Script, "値がありません。", first);
    entries = Diagnostics::Snapshot();
    Check(entries.size() == 3, "the same message from two objects is two problems");
    const auto* newest = Newest(entries);
    Check(newest != nullptr && newest->place.objectId == 10 && newest->count == 2 && newest->title == "値がありません。",
          "a repeated problem moves to the newest place and a Japanese message is kept as it is");
    Check(newest != nullptr && newest->hint.find("ノード") != std::string::npos, "script problems point at the node");
    Check(Diagnostics::Count(Severity::Error) == 3 && Diagnostics::Count(Severity::Warning) == 0, "problems are counted by kind");

    // Every row of the table turns into Japanese without leftovers.
    const char* messages[] = {
        "Texture GUID could not be resolved: 1234",
        "Not a valid OGG Vorbis file (code -132): Resources/Audio/a.ogg",
        "MP3 needs Windows Media Foundation, which this PC does not have (install the Media Feature Pack): a.mp3",
        "Texture limit reached (4096).",
        "Duplicate GameObject ID: 42",
        "Only one Camera component is currently supported.",
        "Unexpected end of JSON.",
        "Debug startup Scene load failed.\n\nUnexpected end of JSON.\n\nThe built-in Scene will remain open.",
        "Scene file is not registered: abcd",
    };
    for (const char* message : messages) {
        const auto explanation = Diagnostics::Explain(message, Source::Engine);
        Check(explanation.title != message && explanation.title.find("{x}") == std::string::npos && !explanation.hint.empty(), message);
    }
    Check(Diagnostics::Explain("Texture GUID could not be resolved: 1234", Source::Asset).title == "使っている画像が見つかりません（GUID 1234）",
          "the rest of the message fills the title");
    Check(Diagnostics::Explain("Duplicate GameObject ID: 42", Source::Scene).title == "同じIDのオブジェクトが2つあります（ID 42）",
          "an ID fills the title");
    Check(Diagnostics::Explain("Something new.", Source::Texture).title == "Something new." &&
              Diagnostics::Explain("Something new.", Source::Texture).hint.find("画像") != std::string::npos,
          "an unknown message keeps its text and gets a hint for where it came from");

    // Play mode marks what happened while playing.
    Diagnostics::Clear();
    Diagnostics::Report(Severity::Error, Source::Engine, "before play");
    Diagnostics::SetPlaying(true);
    Check(Diagnostics::PlayErrorCount() == 0, "starting play starts the count again");
    Diagnostics::Report(Severity::Error, Source::Engine, "during play");
    Diagnostics::Report(Severity::Error, Source::Engine, "during play");
    Diagnostics::Report(Severity::Warning, Source::Engine, "a warning");
    Check(Diagnostics::PlayErrorCount() == 2, "every error while playing is counted, warnings are not");
    entries = Diagnostics::Snapshot();
    Check(entries.size() == 3 && !entries[0].duringPlay && entries[1].duringPlay, "reports made while playing are marked");
    Diagnostics::SetPlaying(false);
    Diagnostics::Report(Severity::Error, Source::Engine, "after play");
    Check(Diagnostics::PlayErrorCount() == 2, "stopping keeps the count until the next play");

    // The list has a size limit, and notes go before errors.
    Diagnostics::Clear();
    Diagnostics::Report(Severity::Error, Source::Engine, "the one real error");
    for (size_t i = 0; i < Diagnostics::kMaximumEntries + 50; ++i) {
        Diagnostics::Report(Severity::Info, Source::Engine, "note " + std::to_string(i));
    }
    entries = Diagnostics::Snapshot();
    Check(entries.size() == Diagnostics::kMaximumEntries, "the list keeps a fixed number of problems");
    Check(!entries.empty() && entries.front().detail == "the one real error", "a flood of notes does not push out an error");

    // Reports can come from any thread (audio streaming, lock checks).
    Diagnostics::Clear();
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t) {
        threads.emplace_back([t] {
            for (int i = 0; i < 500; ++i) {
                Diagnostics::Report(Severity::Warning, Source::Engine, "thread " + std::to_string(t));
            }
        });
    }
    for (auto& thread : threads) thread.join();
    entries = Diagnostics::Snapshot();
    unsigned total = 0;
    for (const auto& entry : entries) total += entry.count;
    Check(entries.size() == 4 && total == 2000, "reports from many threads are all counted");
    Diagnostics::Report(Severity::Error, Source::Engine, "");
    Check(Diagnostics::Snapshot().size() == 4, "an empty message is ignored");
    Diagnostics::Clear();
}
size_t CountKey(const std::vector<SceneChecks::Issue>& issues, const std::string& key, uint64_t object = 0) {
    size_t count = 0;
    for (const auto& issue : issues) {
        if (issue.key == key && (object == 0 || issue.objectId == object)) ++count;
    }
    return count;
}

void TestSceneChecks(const fs::path& folder) {
    using N = VisualScriptNodeType;
    Scene scene;
    SceneChecks::Options options;
    options.assetExists = [](const std::string& guid) { return guid == "known"; };
    Check(SceneChecks::Run(scene, options).empty(), "an empty scene has nothing to report");

    auto& sprite = scene.CreateGameObject("Sprite");
    sprite.AddComponent<SpriteRendererComponent>(nullptr, 0, "lost");
    auto issues = SceneChecks::Run(scene, options);
    Check(CountKey(issues, "no-camera") == 1, "a scene that draws something without a camera is reported");
    Check(CountKey(issues, "sprite-image-missing", sprite.GetId()) == 1, "a picture whose GUID is gone is reported on its object");
    auto& camera = scene.CreateGameObject("Camera");
    camera.AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
    sprite.GetComponent<SpriteRendererComponent>()->SetTextureAsset(0, "known");
    issues = SceneChecks::Run(scene, options);
    Check(CountKey(issues, "no-camera") == 0 && CountKey(issues, "sprite-image-missing") == 0, "fixing the scene clears the reports");
    auto& second = scene.CreateGameObject("Camera 2");
    second.AddComponent<CameraComponent>(nullptr, nullptr, nullptr);
    issues = SceneChecks::Run(scene, options);
    Check(CountKey(issues, "many-cameras") == 1 && issues.front().severity == Severity::Error, "two cameras are an error, listed first");
    scene.DestroyGameObjectImmediate(second);

    auto& player = scene.CreateGameObject("Player");
    player.AddComponent<RigidbodyComponent>();
    auto* script = player.AddComponent<VisualScriptComponent>();
    auto& graph = script->GetGraph();
    graph.Clear();
    const int hit = graph.AddNode(N::EventCollisionEnter).id;
    const int sound = graph.AddNode(N::PlayAudio).id;
    graph.Connect(hit, 0, sound, 0);
    issues = SceneChecks::Run(scene, options);
    Check(CountKey(issues, "rigidbody-without-collider", player.GetId()) == 1, "a falling body without a collider is reported");
    Check(CountKey(issues, "collision-without-collider", player.GetId()) == 1, "a collision event that can never happen is reported");
    Check(CountKey(issues, "sound-not-chosen", player.GetId()) == 1, "a sound node without a file is reported");
    for (const auto& issue : issues) {
        if (issue.key == "collision-without-collider") Check(issue.nodeId == hit, "the report points at the event node");
        Check(!issue.title.empty() && !issue.hint.empty(), "every report says what to do");
    }
    const auto marks = SceneChecks::WorstByObject(issues);
    Check(marks.count(player.GetId()) == 1 && marks.at(player.GetId()) == Severity::Warning && marks.count(0) == 0,
          "the hierarchy gets one mark per object");

    graph.FindNode(sound)->stringValue = Utf8(folder / "Missing.wav");
    issues = SceneChecks::Run(scene, options);
    Check(CountKey(issues, "sound-missing", player.GetId()) == 1, "a sound file that is not there is reported");
    options.checkFiles = false;
    Check(CountKey(SceneChecks::Run(scene, options), "sound-missing") == 0, "file checks can be left out");
    options.checkFiles = true;
    WriteFile(folder / "Missing.wav", "RIFF");
    player.AddComponent<ColliderComponent>(nullptr, 0);
    issues = SceneChecks::Run(scene, options);
    Check(CountKey(issues, "sound-missing") == 0 && CountKey(issues, "collision-without-collider") == 0 &&
              CountKey(issues, "rigidbody-without-collider") == 0,
          "adding the collider and the file clears the reports");

    script->SetScriptPath(Utf8(folder / "Gone.vscript"));
    Check(CountKey(SceneChecks::Run(scene, options), "script-file-missing", player.GetId()) == 1, "a script whose file is gone is reported");
}
void TestPlayValueKeeper() {
    const std::string edit =
        R"({"format":"CG2Scene","gameObjects":[)"
        R"({"id":1,"name":"Player","transform":{"position":[0,0,0]},"components":[{"type":"Rigidbody","prefabComponentId":"A","mass":1},{"type":"Collider","prefabComponentId":"B","radius":0.5}]},)"
        R"({"id":2,"name":"Enemy","transform":{"position":[5,0,0]},"components":[]}]})";
    const std::string play =
        R"({"format":"CG2Scene","gameObjects":[)"
        R"({"id":1,"name":"Player","transform":{"position":[3,1,0]},"components":[{"type":"Rigidbody","prefabComponentId":"A","mass":9},{"type":"Collider","prefabComponentId":"B","radius":2}]},)"
        R"({"id":2,"name":"Enemy","transform":{"position":[9,9,9]},"components":[]},)"
        R"({"id":3,"name":"Bullet","transform":{"position":[1,1,1]},"components":[]}]})";
    PlayValueKeeper::Result result;
    std::string error;
    const std::set<PlayValueKeeper::Key> keys{{1, "transform"}, {1, "A"}, {3, "transform"}, {1, "Z"}};
    Check(PlayValueKeeper::Merge(play, edit, keys, result, error), "the kept values merge");
    Check(result.kept.size() == 2 && result.missing.size() == 2, "a part made during play or not in the scene is reported, not invented");
    VisualScriptJson::JsonValue merged;
    Check(VisualScriptJson::JsonParser(result.json).Parse(merged, error), "the merged scene is valid JSON");
    const auto& objects = merged.Find("gameObjects")->array;
    Check(objects.size() == 2, "objects created during play do not come back");
    const auto& player = objects[0];
    Check(player.Find("transform")->Find("position")->array[0].number == 3, "the kept transform has the play value");
    const auto& components = player.Find("components")->array;
    Check(components[0].Find("mass")->number == 9, "the kept component has the play value");
    Check(components[1].Find("radius")->number == 0.5, "a part that was not kept stays as before play");
    Check(objects[1].Find("transform")->Find("position")->array[0].number == 5, "other objects stay as before play");
    Check(!PlayValueKeeper::Merge("{broken", edit, keys, result, error) && !error.empty(), "a damaged scene is an error");
}
void TestSceneTemplates(const fs::path& folder) {
    const auto root = folder / "TemplateProject" / "Resources";
    fs::create_directories(root / "Scenes");
    Graphics graphics;
    AssetManager assets;
    Check(assets.Initialize(&graphics, Utf8(root)), "an empty project registers");
    const auto target = Utf8(root / "Scenes" / u8"ステージ");
    Check(SceneTemplates::List().size() == 5, "five templates are offered");
    for (const auto& info : SceneTemplates::List()) {
        SceneTemplates::Result result;
        std::string error;
        const bool built = SceneTemplates::Build(assets, info.kind, target, "Sample", result, error);
        Check(built && result.plan.valid && !result.scenes.empty(), info.name);
        if (!built) {
            std::printf("  %s: %s\n", info.name, error.c_str());
            continue;
        }
        for (const auto& scene : result.scenes) {
            bool planned = false;
            for (const auto& file : result.plan.files) {
                if (fs::path(std::u8string(reinterpret_cast<const char8_t*>(file.destination.data()), file.destination.size())) ==
                        fs::path(std::u8string(reinterpret_cast<const char8_t*>(scene.path.data()), scene.path.size())) &&
                    !file.inlineData.empty()) {
                    planned = true;
                    std::string validation;
                    Check(SceneSerializer::ValidateJson(file.inlineData, validation), "a template scene is a valid scene");
                }
            }
            Check(planned, "every template scene is a file in the plan");
        }
        if (info.kind == SceneTemplates::Kind::TitleAndSettings) {
            Check(result.scenes.size() == 2 && result.scenes[0].first && !result.scenes[1].first && !result.scenes[0].guid.empty(),
                  "the title goes first and the settings screen follows");
            for (const auto& file : result.plan.files) {
                if (file.destination.ends_with("_Title.json")) {
                    Check(file.inlineData.find(result.scenes[1].guid) != std::string::npos, "the title's settings button goes to the settings scene");
                }
                if (file.destination.ends_with("_Settings.json")) {
                    Check(file.inlineData.find(result.scenes[0].guid) != std::string::npos, "the settings back button returns to the title");
                }
            }
        }
    }
    SceneTemplates::Result result;
    std::string error;
    Check(!SceneTemplates::Build(assets, SceneTemplates::Kind::TopDown2D, target, "bad/name", result, error) && !error.empty(),
          "a name with a folder separator is refused");
}
void TestGuideTour() {
    using N = VisualScriptNodeType;
    const auto& lessons = GuideTour::Lessons();
    Check(!lessons.empty() && lessons[0].steps.size() == 9, "the first lesson has nine steps");
    for (const auto& step : lessons[0].steps) {
        Check(!step.title.empty() && !step.body.empty() && step.done != nullptr && step.window.find("###") != std::string::npos,
              "every step says what to do, where, and how it is checked");
    }
    Scene scene;
    GuideTour::Runner guide;
    GuideTour::State state;
    state.scene = &scene;
    guide.Start(0);
    Check(guide.Active() && guide.StepIndex() == 0, "the lesson starts at the first step");
    Check(!guide.Update(state), "nothing done yet, so the step stays");

    // 1. A template player.
    auto& player = scene.CreateGameObject("Player");
    player.AddComponent<VisualScriptComponent>()->SetScriptPath("Resources/Scenes/MyStage/MyStage_Controls.vscript");
    Check(guide.Update(state) && guide.StepIndex() == 1, "a scene made from a template finishes step 1");
    // 2. Play for a few seconds, 3. stop.
    state.playing = true;
    state.playSeconds = 1;
    Check(!guide.Update(state), "a moment of play is not enough");
    state.playSeconds = 3.5;
    Check(guide.Update(state) && guide.StepIndex() == 2, "playing for a while finishes step 2");
    Check(!guide.Update(state), "still playing, so stopping is not done");
    state.playing = false;
    Check(guide.Update(state) && guide.StepIndex() == 3, "stopping finishes step 3");
    // 4. An enemy, 5. its collider.
    auto& enemy = scene.CreateGameObject(reinterpret_cast<const char*>(u8"敵A"));
    Check(GuideTour::FindEnemy(scene) == &enemy && guide.Update(state) && guide.StepIndex() == 4, "an object named enemy finishes step 4");
    Check(!guide.Update(state), "an enemy without a collider is not done");
    enemy.AddComponent<ColliderComponent>(nullptr, 0);
    Check(guide.Update(state) && guide.StepIndex() == 5, "a collider finishes step 5");
    // 6. A gauge.
    scene.CreateGameObject("HP").AddComponent<UIElementComponent>()->kind = UIElementComponent::Kind::Gauge;
    Check(guide.Update(state) && guide.StepIndex() == 6, "a gauge finishes step 6");
    // 7. The collision event leads to the gauge node, even through another node.
    auto& graph = enemy.AddComponent<VisualScriptComponent>()->GetGraph();
    graph.Clear();
    const int hit = graph.AddNode(N::EventCollisionEnter).id;
    const int wait = graph.AddNode(N::Delay).id;
    const int gauge = graph.AddNode(N::SetUIGauge).id;
    Check(!guide.Update(state), "nodes that are not connected are not done");
    graph.Connect(hit, 0, wait, 0);
    graph.Connect(wait, 0, gauge, 0);
    Check(GuideTour::HitChangesGauge(scene) && guide.Update(state) && guide.StepIndex() == 7, "a hit that reaches the gauge finishes step 7");
    // 8. Play to check, 9. save.
    state.playing = true;
    state.playSeconds = 6;
    Check(guide.Update(state) && guide.StepIndex() == 8, "playing to check finishes step 8");
    state.playing = false;
    Check(!guide.Update(state), "not saved yet");
    state.sceneSaved = true;
    Check(guide.Update(state) && guide.Finished(), "saving finishes the lesson");

    guide.Start(0, 4);
    guide.Back();
    Check(guide.StepIndex() == 3 && !guide.Finished(), "going back works, and a lesson can resume at a saved step");
    guide.Next();
    Check(guide.StepIndex() == 4, "a step can be skipped");
}
void TestNodeExamples() {
    using N = VisualScriptNodeType;
    Check(NodeExamples::All().size() >= 25, "the nodes beginners use first have examples");
    for (const auto& example : NodeExamples::All()) {
        VisualScriptGraph graph;
        graph.Clear();
        const int anchor = graph.AddNode(example.type, 400, 300).id;
        std::vector<int> added;
        std::string message;
        const bool inserted = NodeExamples::Insert(graph, anchor, added, message);
        Check(inserted && message.empty() && added.size() == example.pieces.size() && graph.GetLinks().size() == example.links.size(),
              example.summary.c_str());
        if (!inserted) std::printf("  %s\n", message.c_str());
        Check(example.summary.rfind("例: ", 0) == 0, "every example reads as an example");
        std::string error;
        VisualScriptGraph reloaded;
        Check(reloaded.LoadFromJson(graph.ToJson(), error), "a graph with an example saves and loads");
    }
    // An event that already leads somewhere keeps its link.
    VisualScriptGraph graph;
    graph.Clear();
    const int start = graph.AddNode(N::EventStart).id;
    const int mine = graph.AddNode(N::PlayAudio).id;
    graph.Connect(start, 0, mine, 0);
    const auto before = graph.GetLinks();
    std::vector<int> added;
    std::string message;
    Check(NodeExamples::Insert(graph, start, added, message) && !message.empty(), "an example next to a connected event says what it left out");
    bool kept = false;
    for (const auto& link : graph.GetLinks()) {
        if (link.sourceNodeId == start && link.targetNodeId == mine) kept = true;
    }
    Check(kept, "an example never rewires what someone built");
    Check(!NodeExamples::Insert(graph, mine + 1000, added, message) && !message.empty(), "a missing node is an error");
    const int plain = graph.AddNode(N::FloatValue).id;
    const auto count = graph.GetNodes().size();
    Check(!NodeExamples::Insert(graph, plain, added, message) && graph.GetNodes().size() == count, "a node without an example leaves the graph as it was");
}
void TestExperience(const fs::path& folder) {
    using L = EditorExperience::Level;
    const auto root = Utf8(folder / "ExperienceProject");
    L level = L::Detailed;
    Check(!EditorExperience::Load(root, level), "nothing is saved at first, so the editor can start simple");
    Check(EditorExperience::Save(root, L::Standard) && EditorExperience::Load(root, level) && level == L::Standard, "the level is remembered");
    Check(EditorExperience::Save(root, L::Detailed) && EditorExperience::Load(root, level) && level == L::Detailed, "the level can change");
    WriteFile(folder / "ExperienceProject" / ".local" / "Editor" / "Experience.json", "{broken");
    Check(!EditorExperience::Load(root, level), "a damaged file is ignored");
    Check(!EditorExperience::ShowsAdvancedPanels(L::Simple) && EditorExperience::ShowsAdvancedPanels(L::Standard),
          "the simple view hides the render settings");
    Check(!EditorExperience::ShowsObjectDetails(L::Simple) && EditorExperience::ShowsObjectDetails(L::Detailed), "IDs and layers are for the other views");
    int simple = 0;
    for (int type = 0; type < 23; ++type) {
        if (EditorExperience::ShowsComponent(L::Simple, type)) ++simple;
        Check(EditorExperience::ShowsComponent(L::Standard, type), "the standard view lists every component");
    }
    Check(simple == 16 && EditorExperience::ShowsComponent(L::Simple, 9) && !EditorExperience::ShowsComponent(L::Simple, 18),
          "the simple view lists what a first game needs");
}
void TestTrash(const fs::path& folder) {
    const auto project = folder / u8"ゴミ箱テスト";
    const auto resources = project / "Resources";
    const auto rootText = Utf8(project);
    WriteFile(resources / "Audio" / "Hit.wav", "RIFF....");
    WriteFile(resources / "Audio" / "Hit.wav.meta", R"({"guid": "hit-guid", "type": "Audio"})");
    WriteFile(resources / "Scenes" / "Stage.json", R"({"nodes":[{"stringValue":"Resources/Audio/Hit.wav"}],"texture":"hit-guid"})");
    WriteFile(resources / "Scenes" / "Title.json", R"({"nothing":"here"})");
    const auto needles = AssetTrash::Needles(rootText, Utf8(resources / "Audio" / "Hit.wav"));
    Check(needles.size() == 2, "an asset is found by its GUID and its path");
    const auto usages = AssetTrash::FindUsages(rootText, Utf8(resources), needles, {"Resources/Audio/Hit.wav", "Resources/Audio/Hit.wav.meta"});
    Check(usages.size() == 1 && usages[0].file == "Resources/Scenes/Stage.json" && usages[0].count == 2, "the file that uses the asset is listed, with how often");

    AssetTrash::Item item;
    std::string error;
    Check(AssetTrash::Move(rootText, Utf8(resources / "Audio" / "Hit.wav"), item, error), "an asset goes to the trash");
    Check(!fs::exists(resources / "Audio" / "Hit.wav") && !fs::exists(resources / "Audio" / "Hit.wav.meta"), "the file and its .meta leave together");
    auto items = AssetTrash::List(rootText);
    Check(items.size() == 1 && items[0].originalPath == "Resources/Audio/Hit.wav" && !items[0].when.empty(), "the trash lists it with where it was");
    Check(!AssetTrash::Move(rootText, Utf8(folder / "Outside.txt"), item, error) && !error.empty(), "files outside the project are refused");
    WriteFile(resources / "Audio" / "Hit.wav", "new");
    Check(!AssetTrash::Restore(rootText, items[0], error) && !error.empty(), "restoring never overwrites a new file");
    fs::remove(resources / "Audio" / "Hit.wav");
    Check(AssetTrash::Restore(rootText, items[0], error) && fs::exists(resources / "Audio" / "Hit.wav") && fs::exists(resources / "Audio" / "Hit.wav.meta"),
          "restoring puts the file and its .meta back");
    Check(AssetTrash::List(rootText).empty(), "a restored item leaves the trash");

    Check(AssetTrash::Move(rootText, Utf8(resources / "Scenes"), item, error) && item.directory && !fs::exists(resources / "Scenes"), "a folder can go to the trash");
    Check(AssetTrash::Empty(rootText, error) && AssetTrash::List(rootText).empty(), "the trash can be emptied");

    // Objects: what points at the one being deleted.
    Scene scene;
    auto& target = scene.CreateGameObject("Goal");
    auto& child = scene.CreateGameObject("Flag");
    child.SetParent(&target);
    auto& player = scene.CreateGameObject("Player");
    auto* script = player.AddComponent<VisualScriptComponent>();
    script->GetObjectReferences()["Target"] = child.GetId();
    script->GetGraph().Clear();
    script->GetGraph().AddNode(VisualScriptNodeType::FindGameObject).stringValue = "Goal";
    auto uses = SceneChecks::UsesOf(scene, target.GetId());
    Check(uses.size() == 2, "a reference to a child and a search by name are both found");
    Check(SceneChecks::UsesOf(scene, player.GetId()).empty(), "an object nothing points at has no uses");
    script->GetObjectReferences()["Self"] = player.GetId();
    Check(SceneChecks::UsesOf(scene, player.GetId()).empty(), "pointing at itself is not a use from outside");
}
std::string Bytes(std::initializer_list<int> values) {
    std::string text;
    for (int value : values) text.push_back(static_cast<char>(value));
    return text;
}
std::string Little(uint32_t value, int count) {
    std::string text;
    for (int i = 0; i < count; ++i) text.push_back(static_cast<char>((value >> (8 * i)) & 0xFF));
    return text;
}

void TestImportRules(const fs::path& folder) {
    const auto root = Utf8(folder / "ImportProject" / "Resources");
    Check(ImportRules::FolderFor("C:/x/Hero.PNG") == "Textures" && ImportRules::FolderFor("bgm.ogg") == "Audio" &&
              ImportRules::FolderFor("shot.mp3") == "Audio" && ImportRules::FolderFor("font.ttf") == "Fonts" &&
              ImportRules::FolderFor("notes.txt").empty(),
          "each kind of file has its folder");
    Check(ImportRules::SuggestDestination(root, "C:/x/Hero.png", "fallback") == root + "/Textures", "pictures go to Textures");
    Check(ImportRules::SuggestDestination(root, "C:/x/Robot.fbx", "fallback") == root + "/Models/Robot", "a model gets a folder of its own");
    Check(ImportRules::SuggestDestination(root, "C:/x/readme.txt", "fallback") == "fallback", "other files stay where they are put");

    // A PNG header that says 4096 x 1024.
    const auto png = folder / "Import" / u8"大きい.png";
    WriteFile(png, Bytes({0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A, 0, 0, 0, 13, 'I', 'H', 'D', 'R', 0, 0, 0x10, 0, 0, 0, 0x04, 0}));
    int width = 0, height = 0;
    Check(ImportRules::ImageSize(Utf8(png), width, height) && width == 4096 && height == 1024, "a PNG's size is read from its header");
    auto warnings = ImportRules::Check(Utf8(png));
    Check(warnings.size() == 1 && warnings[0].title.find("4096") != std::string::npos && !warnings[0].hint.empty(), "a 4K picture is warned about");
    // A JPEG with a comment before the frame header: 640 x 480.
    const auto jpg = folder / "Import" / "small.jpg";
    WriteFile(jpg, Bytes({0xFF, 0xD8, 0xFF, 0xFE, 0, 4, 'h', 'i', 0xFF, 0xC0, 0, 17, 8, 0x01, 0xE0, 0x02, 0x80}));
    Check(ImportRules::ImageSize(Utf8(jpg), width, height) && width == 640 && height == 480, "a JPEG's size is read from its frame header");
    Check(ImportRules::Check(Utf8(jpg)).empty(), "a small picture has nothing to warn about");
    // A WAV header for 30 seconds of CD sound (the data itself is not needed to read the length).
    const auto wav = folder / "Import" / "long.wav";
    const uint32_t rate = 44100 * 4;
    WriteFile(wav, "RIFF" + Little(36, 4) + "WAVEfmt " + Little(16, 4) + Little(1, 2) + Little(2, 2) + Little(44100, 4) + Little(rate, 4) +
                       Little(4, 2) + Little(16, 2) + "data" + Little(rate * 30, 4));
    double seconds = 0;
    Check(ImportRules::WavSeconds(Utf8(wav), seconds) && seconds > 29.9 && seconds < 30.1, "a WAV's length is read from its header");
    warnings = ImportRules::Check(Utf8(wav));
    Check(warnings.size() == 1 && warnings[0].hint.find("OGG") != std::string::npos, "a long WAV is pointed at OGG");
    Check(ImportRules::CheckAll(Utf8(folder / "Import")).size() == 2, "a folder is checked file by file");
    Check(!ImportRules::ImageSize(Utf8(wav), width, height) && !ImportRules::WavSeconds(Utf8(png), seconds), "the wrong kind of file is not misread");
}
void TestTeamGit(const fs::path& folder) {
    // The status text git prints, read without git.
    auto parsed = TeamGit::ParseStatus("## main...origin/main [ahead 2, behind 3]\n M Resources/Scenes/A.json\n?? Resources/" +
                                       std::string(reinterpret_cast<const char*>(u8"音.wav")) + "\nUU Resources/Scenes/B.json\n M Source/Core/Engine.cpp\n"
                                       "R  Resources/Old.png -> Resources/New.png\n");
    Check(parsed.branch == "main" && parsed.upstream == "origin/main" && parsed.ahead == 2 && parsed.behind == 3, "branch and counts are read");
    Check(parsed.changed.size() == 3 && parsed.changed[2] == "Resources/New.png", "game data changes are listed, renames by their new name");
    Check(parsed.conflicts.size() == 1 && parsed.otherChanges.size() == 1 && parsed.otherChanges[0] == "Source/Core/Engine.cpp",
          "conflicts and engine code are kept apart");
    Check(TeamGit::ParseStatus("## No commits yet on main\n").branch == "main", "a new repository's branch is read");

    std::string output;
    if (!TeamGit::Run(Utf8(folder), {"--version"}, output)) {
        std::printf("  SKIPPED: git is not installed\n");
        return;
    }
    // Two people and a shared server, all in a temporary folder.
    const auto base = folder / "Git";
    const auto server = base / "server.git";
    const auto alice = base / "alice", bob = base / u8"ぼぶ";
    fs::create_directories(base);
    Check(TeamGit::Run(Utf8(base), {"init", "--bare", "-b", "main", Utf8(server)}, output), "a server repository");
    const auto setup = [&](const fs::path& person, const char* name) {
        Check(TeamGit::Run(Utf8(base), {"clone", "-c", "core.autocrlf=false", Utf8(server), Utf8(person)}, output), "a clone");
        TeamGit::Run(Utf8(person), {"config", "user.name", name}, output);
        TeamGit::Run(Utf8(person), {"config", "user.email", std::string(name) + "@example.com"}, output);
    };
    setup(alice, "Alice");
    WriteFile(alice / "Resources" / "Scenes" / "Stage.json", "{\"a\":1}\n");
    WriteFile(alice / "Source" / "Engine.cpp", "// engine\n");
    Check(!TeamGit::Share(Utf8(alice), "").ok, "sharing needs a word about what was done");
    auto shared = TeamGit::Share(Utf8(alice), reinterpret_cast<const char*>(u8"ステージを追加"));
    Check(shared.ok && shared.status.changed.empty() && shared.status.ahead == 0, shared.message.c_str());
    Check(shared.status.otherChanges.size() == 1, "engine code is not sent by the share button");
    Check(TeamGit::Share(Utf8(alice), "again").message.find("ありません") != std::string::npos, "nothing new to share is said plainly");

    setup(bob, "Bob");
    Check(fs::exists(bob / "Resources" / "Scenes" / "Stage.json") && !fs::exists(bob / "Source" / "Engine.cpp"), "the other person gets only the game data");
    // Alice changes the stage; Bob gets it with the button.
    WriteFile(alice / "Resources" / "Scenes" / "Stage.json", "{\"a\":2}\n");
    Check(TeamGit::Share(Utf8(alice), "change").ok, "a second share");
    Check(TeamGit::ReadStatus(Utf8(bob), true).behind == 1, "checking the server shows a new change waiting");
    auto pulled = TeamGit::Pull(Utf8(bob));
    Check(pulled.ok, pulled.message.c_str());
    std::ifstream stage(bob / "Resources" / "Scenes" / "Stage.json");
    std::string text((std::istreambuf_iterator<char>(stage)), std::istreambuf_iterator<char>());
    stage.close();
    Check(text == "{\"a\":2}\n", "the latest version arrives");
    // Both change the same line: Bob's share is refused, his pull reports the conflict.
    WriteFile(alice / "Resources" / "Scenes" / "Stage.json", "{\"a\":3}\n");
    Check(TeamGit::Share(Utf8(alice), "alice").ok, "Alice shares first");
    WriteFile(bob / "Resources" / "Scenes" / "Stage.json", "{\"a\":4}\n");
    auto late = TeamGit::Share(Utf8(bob), "bob");
    Check(!late.ok && late.message.find("最新を取得") != std::string::npos && late.status.ahead == 1, "sharing after someone else says to get the latest first");
    auto conflict = TeamGit::Pull(Utf8(bob));
    Check(!conflict.ok && conflict.status.conflicts.size() == 1 && conflict.message.find("競合") != std::string::npos, "a conflict is reported, with what to do");
    Check(!TeamGit::Share(Utf8(bob), "try").ok && !TeamGit::Pull(Utf8(bob)).ok, "nothing more happens until the conflict is fixed");
    Check(TeamGit::Run(Utf8(bob), {"merge", "--abort"}, output), "the test cleans up the merge");
    // Unshared changes in a file the pull would touch.
    WriteFile(alice / "Resources" / "Scenes" / "Stage.json", "{\"a\":5}\n");
    Check(TeamGit::Share(Utf8(alice), "five").ok, "another share");
    TeamGit::Run(Utf8(bob), {"reset", "--hard", "origin/main~1"}, output);
    WriteFile(bob / "Resources" / "Scenes" / "Stage.json", "{\"a\":6}\n");
    auto blocked = TeamGit::Pull(Utf8(bob));
    Check(!blocked.ok && blocked.message.find("保存して共有") != std::string::npos, "a pull that would overwrite unshared work says to share first");
    Check(!TeamGit::ReadStatus(Utf8(folder / "NotARepository"), false).repository, "a folder outside git is reported");
}
} // namespace

int main() {
    _CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
    _CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
    const auto folder = fs::temp_directory_path() / "CG2BeginnerToolsTests";
    std::error_code ec;
    fs::remove_all(folder, ec);
    fs::create_directories(folder);
    const auto run = [](const char* name, const auto& test) {
        std::printf("%s\n", name);
        std::fflush(stdout);
        try {
            test();
        } catch (const std::exception& exception) {
            std::printf("FAILED: %s threw: %s\n", name, exception.what());
            ++failures;
        }
    };
    run("Problem list", [] { TestDiagnostics(); });
    run("Speed", [&] { TestSpeed(folder); });
    run("Graph JSON cache", [] { TestGraphJsonCache(); });
    run("Scene checks", [&] { TestSceneChecks(folder); });
    run("Keep values after play", [] { TestPlayValueKeeper(); });
    run("Scene templates", [&] { TestSceneTemplates(folder); });
    run("Guide tour", [] { TestGuideTour(); });
    run("Node examples", [] { TestNodeExamples(); });
    run("Editor views", [&] { TestExperience(folder); });
    run("Trash and uses", [&] { TestTrash(folder); });
    run("Import rules", [&] { TestImportRules(folder); });
    run("Git buttons", [&] { TestTeamGit(folder); });
    fs::remove_all(folder, ec);
    std::printf(failures ? "%d checks failed\n" : "Beginner tools tests passed (%d failures)\n", failures);
    return failures ? 1 : 0;
}
