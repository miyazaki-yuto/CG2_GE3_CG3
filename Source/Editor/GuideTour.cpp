#include "GuideTour.h"

#include "ColliderComponent.h"
#include "GameObject.h"
#include "Scene.h"
#include "UIElementComponent.h"
#include "VisualScriptComponent.h"
#include "VisualScriptGraph.h"

#include <algorithm>

namespace {
using N = VisualScriptNodeType;

std::string Lower(std::string text) {
    for (auto& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

template <class Visit> void EachScript(const Scene& scene, const Visit& visit) {
    for (const auto& object : scene.GetGameObjects()) {
        if (object->IsPendingDestroy()) continue;
        for (const auto& component : object->GetComponents()) {
            if (const auto* script = dynamic_cast<const VisualScriptComponent*>(component.get())) visit(*object, *script);
        }
    }
}

// True when an event of the given type leads (through any number of links) to a node of the target type.
bool Reaches(const VisualScriptGraph& graph, N from, N to) {
    std::vector<int> open;
    for (const auto& node : graph.GetNodes()) {
        if (node.type == from) open.push_back(node.id);
    }
    std::vector<int> seen = open;
    while (!open.empty()) {
        const int id = open.back();
        open.pop_back();
        for (const auto& link : graph.GetLinks()) {
            if (link.sourceNodeId != id) continue;
            const auto* next = graph.FindNode(link.targetNodeId);
            if (next == nullptr) continue;
            if (next->type == to) return true;
            if (std::find(seen.begin(), seen.end(), next->id) == seen.end()) {
                seen.push_back(next->id);
                open.push_back(next->id);
            }
        }
    }
    for (const auto& behavior : graph.GetBehaviors()) {
        if (Reaches(behavior.graph, from, to)) return true;
    }
    return false;
}

constexpr const char* kComposition = "ゲーム構成###Game Composition";
constexpr const char* kPlay = "プレイモード###Play Mode";
constexpr const char* kHierarchy = "ヒエラルキー###Hierarchy";
constexpr const char* kInspector = "インスペクター###Inspector";
constexpr const char* kUI = "UI編集###UI Editor";
constexpr const char* kScript = "ビジュアルスクリプト###Visual Script";
constexpr const char* kProblems = "問題###Problems";
} // namespace

bool GuideTour::HasTemplatePlayer(const Scene& scene) {
    bool found = false;
    EachScript(scene, [&](const GameObject&, const VisualScriptComponent& script) {
        const auto& path = script.GetScriptPath();
        if (path.ends_with("_Controls.vscript")) found = true;
    });
    return found;
}

const GameObject* GuideTour::FindEnemy(const Scene& scene) {
    for (const auto& object : scene.GetGameObjects()) {
        if (object->IsPendingDestroy()) continue;
        const auto name = Lower(object->GetName());
        if (name.find("enemy") != std::string::npos || object->GetName().find("敵") != std::string::npos) return object.get();
    }
    return nullptr;
}

bool GuideTour::HasGauge(const Scene& scene) {
    for (const auto& object : scene.GetGameObjects()) {
        const auto* ui = object->GetComponent<UIElementComponent>();
        if (ui != nullptr && !object->IsPendingDestroy() && ui->kind == UIElementComponent::Kind::Gauge) return true;
    }
    return false;
}

bool GuideTour::HitChangesGauge(const Scene& scene) {
    bool found = false;
    EachScript(scene, [&](const GameObject&, const VisualScriptComponent& script) {
        if (Reaches(script.GetGraph(), N::EventCollisionEnter, N::SetUIGauge)) found = true;
    });
    return found;
}

const std::vector<GuideTour::Lesson>& GuideTour::Lessons() {
    static const std::vector<Lesson> lessons{
        {"first-game",
         "はじめての1本（約15分）",
         "動くキャラを置いて、敵に当たると体力ゲージが減るところまで作ります。",
         {
             {"1. 動くキャラのシーンを作る",
              "「ゲーム構成」の「+」から「ひな形から作成...」を選び、「2D見下ろし」で作成してください。",
              kComposition, "「+」はゲーム構成の左上のボタンです。名前はそのままでかまいません。",
              [](const State& s) { return s.scene != nullptr && HasTemplatePlayer(*s.scene); }},
             {"2. 再生して動かす",
              "「プレイモード」の「再生」を押して、ゲームビューでWASDキーを押してみましょう。画面のふちがオレンジ色になっている間は再生中です。",
              kPlay, "キーが効かないときは、ゲームビューを一度クリックしてください。",
              [](const State& s) { return s.playing && s.playSeconds >= 3.0; }},
             {"3. 停止する",
              "「停止」を押してください。再生中に動かしたものは、停止すると元の位置に戻ります。",
              kPlay, "", [](const State& s) { return !s.playing; }},
             {"4. 敵を置く",
              "ヒエラルキーの「＋ 作成」でオブジェクトを作り、右クリックの「名前を変更」で「Enemy」（または「敵」）にしてください。",
              kHierarchy, "インスペクターでトランスフォームの位置を変えると、置く場所を変えられます。",
              [](const State& s) { return s.scene != nullptr && FindEnemy(*s.scene) != nullptr; }},
             {"5. 敵に当たり判定を付ける",
              "Enemyを選んで、インスペクターの下の「コンポーネント種類」で「AABBコライダー」を選び、「コンポーネントを追加」を押してください。",
              kInspector, "コライダーがないと、ぶつかっても何も起きません。",
              [](const State& s) {
                  const auto* enemy = s.scene != nullptr ? FindEnemy(*s.scene) : nullptr;
                  return enemy != nullptr && enemy->GetComponent<ColliderComponent>() != nullptr;
              }},
             {"6. 体力ゲージを置く",
              "「UI編集」を開いて、ゲージを1つ置いてください。",
              kUI, "UI編集の上の「＋追加」から「ゲージ」を選びます。",
              [](const State& s) { return s.scene != nullptr && HasGauge(*s.scene); }},
             {"7. 当たったらゲージを減らす",
              "Enemyにビジュアルスクリプトを付けて、「衝突したとき」のノードから「UIゲージを更新」のノードへつないでください。ゲージの対象には、置いたゲージを選びます。",
              kScript, "ノードは右クリックか、上の「目的から追加」で探せます。何かおかしいときは「問題」パネルに理由が出ます。",
              [](const State& s) { return s.scene != nullptr && HitChangesGauge(*s.scene); }},
             {"8. 再生して確かめる",
              "再生して、キャラを敵にぶつけてみましょう。ゲージが減れば成功です。エラーが出たら「問題」パネルの行をクリックすると、原因のノードへ移動します。",
              kProblems, "", [](const State& s) { return s.playing && s.playSeconds >= 5.0; }},
             {"9. 保存する",
              "停止して、ゲーム構成の「すべて保存」を押してください。これで完成です！",
              kComposition, "保存するまで、ファイルには書き込まれません。",
              [](const State& s) { return !s.playing && s.sceneSaved; }, true},
         }},
    };
    return lessons;
}

void GuideTour::Runner::Start(size_t lesson, size_t step) {
    const auto& lessons = Lessons();
    if (lesson >= lessons.size()) return;
    lesson_ = lesson;
    step_ = (std::min)(step, lessons[lesson].steps.size() - 1);
    active_ = true;
    finished_ = false;
    stepSeconds_ = 0;
}

const GuideTour::Lesson* GuideTour::Runner::Current() const {
    const auto& lessons = Lessons();
    return lesson_ < lessons.size() ? &lessons[lesson_] : nullptr;
}

const GuideTour::Step* GuideTour::Runner::CurrentStep() const {
    const auto* lesson = Current();
    return lesson != nullptr && step_ < lesson->steps.size() ? &lesson->steps[step_] : nullptr;
}

bool GuideTour::Runner::Update(const State& state) {
    if (!active_ || finished_) return false;
    const auto* step = CurrentStep();
    if (step == nullptr || !step->done || !step->done(state)) return false;
    Next();
    return true;
}

void GuideTour::Runner::Next() {
    const auto* lesson = Current();
    if (lesson == nullptr) return;
    stepSeconds_ = 0;
    if (step_ + 1 >= lesson->steps.size()) {
        finished_ = true;
        return;
    }
    ++step_;
}

void GuideTour::Runner::Back() {
    finished_ = false;
    stepSeconds_ = 0;
    if (step_ > 0) --step_;
}
