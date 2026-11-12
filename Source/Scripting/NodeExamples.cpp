#include "NodeExamples.h"

namespace {
using N = VisualScriptNodeType;
using NodeExamples::Example;
using NodeExamples::Link;
using NodeExamples::Piece;

constexpr float kStep = 300;

Piece P(N type, float dx, float dy = 0) {
    Piece piece{type};
    piece.dx = dx;
    piece.dy = dy;
    return piece;
}
Piece Text(N type, float dx, std::string text, float dy = 0) {
    auto piece = P(type, dx, dy);
    piece.text = std::move(text);
    return piece;
}
Piece Number(N type, float dx, float value, float dy = 0) {
    auto piece = P(type, dx, dy);
    piece.number = value;
    piece.hasNumber = true;
    return piece;
}
Piece Vector(N type, float dx, Vector3 value, float dy = 0) {
    auto piece = P(type, dx, dy);
    piece.vector = value;
    piece.hasVector = true;
    return piece;
}

// "When something happens, do this": the example node is an event and the piece follows it.
Example After(N event, std::string summary, Piece action) {
    action.dx = kStep;
    return {event, std::move(summary), {std::move(action)}, {{-1, 0, 0, 0}}};
}
// "This is what you do when...": the example node is an action and an event comes before it.
Example Before(N action, std::string summary, N event, std::string eventText = {}) {
    auto trigger = Text(event, -kStep, std::move(eventText));
    return {action, std::move(summary), {trigger}, {{0, 0, -1, 0}}};
}
// An action in the middle of a chain: event, the node, then what happens after it.
Example Between(N node, std::string summary, N event, Piece after, std::string eventText = {}) {
    after.dx = kStep;
    return {node, std::move(summary), {Text(event, -kStep, std::move(eventText)), std::move(after)}, {{0, 0, -1, 0}, {-1, 0, 1, 0}}};
}
} // namespace

const std::vector<Example>& NodeExamples::All() {
    static const std::vector<Example> examples = [] {
        std::vector<Example> list;
        // Events: what to connect after them.
        list.push_back(After(N::EventStart, "例: 開始したとき → 「UIテキストを更新」で、最初にメッセージを出す", Text(N::SetUIText, 0, "スタート！")));
        list.push_back(After(N::EventUpdate, "例: 毎フレーム → 「移動する」で、少しずつ右へ動かし続ける", Vector(N::Translate, 0, {0.02f, 0, 0})));
        list.push_back(After(N::EventCollisionEnter, "例: 衝突したとき → 「音声を再生」で、当たった音を鳴らす", P(N::PlayAudio, 0)));
        list.push_back(After(N::EventCollisionExit, "例: 離れたとき → 「UIテキストを更新」で、離れたことを表示する", Text(N::SetUIText, 0, "離れた")));
        list.push_back(After(N::EventButtonClick, "例: ボタンクリック → 「次のシーンへ」で、ゲームを始める", P(N::NextScene, 0)));
        list.push_back(After(N::EventCustom, "例: 「Damage」を受け取ったとき → 「パーティクルを再生」で、やられた演出を出す", P(N::PlayParticles, 0)));
        // Actions: which event usually starts them.
        list.push_back(Before(N::PlayAudio, "例: 衝突したとき → 音声を再生。音声の欄で鳴らすファイルを選びます", N::EventCollisionEnter));
        list.push_back(Before(N::SetUIGauge, "例: 衝突したとき → UIゲージを更新。対象にHPのゲージ、値に残りの体力を入れます", N::EventCollisionEnter));
        list.push_back(Before(N::SetUIText, "例: 開始したとき → UIテキストを更新。対象のテキストに文字を表示します", N::EventStart));
        list.push_back(Before(N::SetUIVisible, "例: ボタンクリック → UI表示を変更。メニューを出したり隠したりします", N::EventButtonClick, "Click"));
        list.push_back(Before(N::NextScene, "例: ボタンクリック → 次のシーンへ。ゲーム構成で次に並んでいるシーンへ進みます", N::EventButtonClick, "Click"));
        list.push_back(Before(N::GoToScene, "例: ボタンクリック → 指定シーンへ。移動先のシーンを選びます", N::EventButtonClick, "Click"));
        list.push_back(Before(N::RestartScene, "例: ボタンクリック → シーンを再開始。ゲームオーバー画面のリトライに使います", N::EventButtonClick, "Click"));
        list.push_back(Before(N::SpawnPrefab, "例: 開始したとき → Prefab生成。敵やアイテムを出します", N::EventStart));
        list.push_back(Before(N::DestroyGameObject, "例: 衝突したとき → オブジェクト削除。拾ったアイテムを消します", N::EventCollisionEnter));
        list.push_back(Before(N::AddImpulse, "例: 衝突したとき → 瞬間的な力を加える。値を(0, 6, 0)にすると跳ね上がります", N::EventCollisionEnter));
        list.push_back(Before(N::PlayParticles, "例: 衝突したとき → パーティクルを再生。火花や煙を出します", N::EventCollisionEnter));
        list.push_back(Before(N::SpawnExplosion, "例: 衝突したとき → 爆発を起こす。自分の位置で巨大な爆発とキノコ雲が起きます", N::EventCollisionEnter));
        list.push_back(Before(N::FireExplosiveBullet, "例: ボタンクリック → 爆発する弾を撃つ。自分の前方へ撃ち、当たった所で爆発します", N::EventButtonClick, "Click"));
        list.push_back(Before(N::SetRendererColor, "例: 衝突したとき → 色を変更。当たったことが目で分かります", N::EventCollisionEnter));
        list.push_back(Before(N::SendCustomEvent, "例: 衝突したとき → カスタムイベント送信。受け取る側は「カスタムイベント受信」で処理します", N::EventCollisionEnter));
        list.push_back(Before(N::SaveGame, "例: ボタンクリック → ゲームをセーブ。セーブ画面のボタンに使います", N::EventButtonClick, "Click"));
        list.push_back(Before(N::HitStop, "例: 衝突したとき → ヒットストップ。一瞬止めて、当たった手ごたえを出します", N::EventCollisionEnter));
        list.push_back(Before(N::VibratePad, "例: 衝突したとき → パッドを振動。当たったことを手に伝えます", N::EventCollisionEnter));
        list.push_back(Before(N::PlayAnimation, "例: 開始したとき → アニメーションを再生。モデルのクリップを選びます", N::EventStart));
        list.push_back(Before(N::StartTimer, "例: 開始したとき → タイマー開始。制限時間やくり返しに使います", N::EventStart));
        list.push_back(Before(N::Translate, "例: 毎フレーム → 移動する。値を小さくすると、ゆっくり動きます", N::EventUpdate));
        // Flow: before and after.
        list.push_back(Between(N::Delay, "例: 開始したとき → 待機 → UIテキストを更新。待つ秒数を決めてから何かをします", N::EventStart,
                               Text(N::SetUIText, 0, "2秒たった")));
        list.push_back(Between(N::DoOnce, "例: 衝突したとき → 一度だけ実行 → 音声を再生。何度当たっても1回だけ鳴らします", N::EventCollisionEnter, P(N::PlayAudio, 0)));
        list.push_back(Between(N::Cooldown, "例: 衝突したとき → クールダウン → 音声を再生。続けて当たっても、少し間をあけて鳴らします", N::EventCollisionEnter,
                               P(N::PlayAudio, 0)));
        list.push_back(Between(N::Sequence, "例: 開始したとき → 順番に実行 → UIテキストを更新（下の出口にも、次の処理をつなげます）", N::EventStart,
                               Text(N::SetUIText, 0, "1つめ")));
        return list;
    }();
    return examples;
}

const NodeExamples::Example* NodeExamples::Find(VisualScriptNodeType type) {
    for (const auto& example : All()) {
        if (example.type == type) return &example;
    }
    return nullptr;
}

bool NodeExamples::Insert(VisualScriptGraph& graph, int anchor, std::vector<int>& added, std::string& error) {
    added.clear();
    const auto* node = graph.FindNode(anchor);
    if (node == nullptr) {
        error = "ノードが見つかりません。";
        return false;
    }
    const auto* example = Find(node->type);
    if (example == nullptr) {
        error = "このノードの使用例はまだありません。";
        return false;
    }
    // Work on a copy, so a failed connection leaves the graph as it was.
    VisualScriptGraph work = graph;
    const float x = node->x, y = node->y;
    std::vector<int> ids;
    for (const auto& piece : example->pieces) {
        auto& created = work.AddNode(piece.type, x + piece.dx, y + piece.dy + 40);
        if (!piece.text.empty()) created.stringValue = piece.text;
        if (piece.hasNumber) created.floatValue = piece.number;
        if (piece.hasVector) created.vectorValue = piece.vector;
        if (piece.hasFlag) created.boolValue = piece.flag;
        ids.push_back(created.id);
    }
    const auto id = [&](int index) { return index < 0 ? anchor : ids[static_cast<size_t>(index)]; };
    bool skipped = false;
    for (const auto& link : example->links) {
        const auto check = work.CanConnect({id(link.from), link.fromPin, VisualScriptGraph::PinDirection::Output, {}}, {id(link.to), link.toPin, VisualScriptGraph::PinDirection::Input, {}});
        if (check.ReplacesExisting()) {
            // The node is already connected there: what someone built is never rewired by an example.
            skipped = true;
            continue;
        }
        std::string reason;
        if (!work.Connect(id(link.from), link.fromPin, id(link.to), link.toPin, &reason)) {
            error = "使用例をつなげませんでした: " + reason;
            return false;
        }
    }
    graph = std::move(work);
    added = std::move(ids);
    error = skipped ? "すでにつながっている所はそのままにして、使用例を置きました。" : std::string{};
    return true;
}
