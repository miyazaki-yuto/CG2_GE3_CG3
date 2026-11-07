# C++ゲームAPIと共通グラフ編集API

`#include "EngineAPI.h"`で公開APIを利用できます。名前空間は`EngineAPI`です。既存のコンポーネントを通じて同じシーン・物理・入力・描画機能を操作するため、Visual ScriptとC++を同じオブジェクトで併用できます。AIが生成するC++もユーザーが書くC++も、同じAPIを使用します。

## C++でゲーム処理を書く

1. `ScriptBehaviour`を継承したクラスを`.cpp`に書きます。
2. `ScriptRegistry::Register<T>`に、一意で変更しない登録ID、表示名、設定の初期値を渡します。
3. ファイルをVisual Studioの**CG2プロジェクトへ追加**し、エンジンを再ビルドして起動します。
4. 対象オブジェクトのインスペクターで「コンポーネント種類 → C++スクリプト → コンポーネントを追加」を選びます。
5. 「スクリプト型」を選び、設定を調整し、シーンを保存します。Prefab保存にも対応しています。
6. 再生すると処理が実行されます。停止すると編集用シーンに戻ります。

動作するサンプル`ExamplePlayerScript.cpp`はプロジェクトに登録済みです。明示的に取り付けたオブジェクトだけに作用します。標準入力アクション`MoveX`（A/D・左スティック横）、`MoveY`（W/S・左スティック縦）、`Jump`（Space・Aボタン）を使い、XZ平面上の移動と、接地時のジャンプを行います。ジャンプにはDynamic RigidbodyとColliderが必要です。

```cpp
#include "EngineAPI.h"

class MyMover final : public EngineAPI::ScriptBehaviour {
public:
    void Update(EngineAPI::GameContext& game, float deltaTime) override {
        float speed = game.Properties().Get<float>("Speed", 3.0f);
        game.Transform().Translate({0, 0, speed * deltaTime});
    }
    void OnCustomEvent(EngineAPI::GameContext& game,
        const std::string& name, float value, GameObject* sender) override {
        (void)sender;
        if (name == "SetSpeed") { game.Properties().Set("Speed", value); }
    }
};

namespace {
EngineAPI::ScriptProperties Defaults() {
    EngineAPI::ScriptProperties settings;
    settings.Set("Speed", 3.0f);
    return settings;
}
[[maybe_unused]] const bool registered =
    EngineAPI::ScriptRegistry::Register<MyMover>("Game.MyMover", "自作の移動", Defaults());
}
```

登録IDの重複は拒否されます。`Register`の戻り値は登録成功の有無です。インスペクターでは再生中のスクリプト型と設定変更をロックします。ソースコードの変更は再ビルドで反映します。実行中のC++コンパイルやDLLの差し替えは行いません。

## ライフサイクルとイベント

| コールバック | 呼び出される場面 |
|---|---|
| `OnEnable(GameContext&)` | 最初の実行開始と、有効化時 |
| `Start(GameContext&)` | 実行インスタンスごとに一度 |
| `Update(GameContext&, float deltaTime)` | 再生中のフレーム更新 |
| `OnDisable(GameContext&)` | 無効化・実行コールバック停止 |
| `OnDestroy(GameContext&)` | 実行インスタンスの破棄 |
| `OnCollisionEnter/Stay/Exit(GameContext&, ColliderComponent&)` | 物理衝突・Trigger接触 |
| `OnCustomEvent(GameContext&, const std::string&, float, GameObject*)` | 名前・数値・送信元付きイベント |
| `OnButtonClick(GameContext&, const std::string&)` | 同じオブジェクトのゲームUIクリック |
| `OnAnimationFinished(GameContext&, const std::string&)` | 同じオブジェクトのアニメーション終了 |

編集用シーンの読み込み・複製・インスペクター表示では、ユーザークラスの生成やゲーム処理の呼び出しを行いません。再生中に生成したPrefabは次の更新でStartします。カスタムイベントはキューで配送し、Start前の受信は延期します。

C++とVisual Scriptのカスタムイベントは双方向に送受信できます。同じオブジェクトの有効なスクリプトへ配送され、イベント名の振り分けはC++側の`OnCustomEvent`で行います。上限は待機128件・1フレーム128件で共通です。

標準C++例外を投げたスクリプトは更新を止め、オブジェクト名・ID・フレーム・コールバックを含むエラーをインスペクターに表示します。デストラクタは例外を投げない設計にしてください。

## 設定値と参照

`ScriptProperties`は`bool`、`float`、`Vector3`、`std::string`、`ObjectReference`を保持します。初期値を登録するとインスペクターに対応する編集欄が表示されます。型を指定して取得します。

```cpp
float speed = game.Properties().Get<float>("Speed", 3.0f);
auto reference = game.Properties().Get<EngineAPI::ObjectReference>("Target");
if (GameObject* target = game.Resolve(reference)) {
    // 削除済みならnullptr。参照はその都度解決します。
}
```

`Set`は成功時trueを返します。同じ名前の設定を別の型へ変更する操作、非有限値、上限超過は拒否します。最大256項目、名前128バイト、文字列8192バイトです。新しい既定項目は読み込み時に補完します。登録済み項目の型が保存値と異なる場合はシーン読み込みを拒否し、現在のシーンを維持します。

設定・登録ID・有効状態はシーンとPrefabへ保存します。`ObjectReference`の64bit IDは精度を落とさず保持し、Prefab生成・階層複製時に内部参照を生成先のIDへ付け替え、外部参照は解除します。未登録の型もデータを保持して読み込むため、登録を戻せば再利用できます。

## ゲーム機能

| `GameContext`のAPI | 用途 |
|---|---|
| `Self()`, `World()`, `Transform()` | 自分、シーン、ローカル/ワールド座標 |
| `Component<T>()`, `Self().AddComponent<T>()` | 既存のコンポーネントAPIを利用 |
| `Input()`, `ActionValue/Pressed/Triggered/Released(name, player = 0)` | 入力アクション、マウス、ゲームパッド。プレイヤーは0〜3 |
| `Find(name)`, `Resolve(ObjectReference)` | オブジェクト検索 |
| `SpawnPrefab(guid, worldPosition, error, parent)` | Prefab生成 |
| `Destroy(object)` | フレーム終端で削除 |
| `Raycast(origin, direction, distance, hit, layers, triggers, ignoreSelf)` | 物理レイ判定 |
| `SendEvent(target, name, value, error)` | C++/Visual Scriptへイベント送信 |
| `SetText`, `SetGauge`, `SetUIVisible` | ゲームUI表示を更新 |
| `Session()` | シーンをまたぐ共有値 |
| `Save(slot, error)`, `Load(slot, error)`, `ChangeScene(path, error)` | 共有値と「セーブする」オブジェクトの保存・読み込み、シーン切り替え予約 |
| `Audio()`, `Shaders()` | シーンが使っている音声・シェーダーサービス |

```cpp
if (auto* body = game.Component<RigidbodyComponent>()) {
    body->SetVelocity({0, 0, 5});
    body->AddForce({0, 10, 0});
}
if (auto* renderer = game.Component<ModelRendererComponent>()) {
    renderer->SetAnimationLooping(false);
    renderer->PlayAnimation("Attack");
    renderer->SetColor({1, 0.3f, 0.3f, 1});
}
if (auto* particles = game.Component<ParticleEmitterComponent>()) {
    particles->Play();
}
std::string error;
if (GameObject* enemy = game.Find("Enemy")) {
    game.SendEvent(*enemy, "Damage", 20, error);
}
```

`Audio()`などの任意サービス、検索、コンポーネント取得はnullptrを確認してください。音声の独立再生には`AudioManager::CreateInstance`を使い、不要になったインスタンスは`ReleaseInstance`で解放します。

ゲームAPIはメインのシミュレーションスレッドで使用します。`GameContext`や生のGameObjectポインターをフレームやシーンの寿命を越えて保持せず、永続参照には`ObjectReference`を使ってください。コールバック中の削除には`game.Destroy`を使い、`RemoveComponent`や即時シーン破棄は実行しないでください。Visual Scriptのノード単位ステップはVisual Scriptが対象です。C++の行単位デバッグにはVisual Studioのブレークポイントを使用します。

## C++からVisual Scriptを編集する

`VisualScriptEdit`は既存の`VisualScriptAuthoring`のC++用ビルダーです。AI用に別の編集実装を作っていません。ピン名・設定名・仕様JSON・検証・版管理・差分のルールは全て共通です。

```cpp
EngineAPI::VisualScriptEdit edit(script.GetGraph());
edit.AddNode("tick", VisualScriptNodeType::EventUpdate)
    .AddNode("move", VisualScriptNodeType::Translate)
    .Set("move", "Movement", Vector3{0, 0, 3})
    .Set("move", "PerSecond", true)
    .Position("tick", 80, 80)
    .Position("move", 400, 80)
    .Connect({"tick", "EventUpdate.Next"}, {"move", "Translate.Execution"});

VisualScriptAuthoring::Preview preview;
if (edit.Preview(script, preview)) {
    // preview.changesの一覧を表示・確認
    if (script.ApplyAuthoringPatch(preview)) {
        script.SaveGraph(); // 保存の成否とGetLastError()を確認
    }
}
```

既存ノードは`edit.Set(4, "Movement", Vector3{0,0,5})`のようにIDで指定します。`AddVariable`/`SetVariable`には`VisualScriptEdit::Value(...)`を渡し、GameObjectの初期値には`Null()`を使います。ノード/線/変数の削除、名前・配置、接続解除・明示的置き換えも利用できます。

`ToJson()`が出す編集JSONはAIが作成するものと同じ形式です。エディターの**スクリプト編集・ファイル同期**へ取り込めば、変更一覧・強調表示・1回のUndoで適用できます。C++からの直接`Apply`はエディターのUndo履歴を操作しません。グラフだけのオーバーロードはファイル監視を行わないため、コンポーネントを編集するときは必ずコンポーネント用の`Preview`/`Apply`を使ってください。

プレビューは元のグラフを変更しません。途中の失敗は全て破棄し、適用時に版と外部ファイルを再確認します。ブレークポイントで処理を保持している間は適用できません。JSON仕様と詳細は[共通編集API](VisualScriptAuthoring.md)を参照してください。


## C++をノード図で確認する

C++スクリプト付きのGameObjectを選び、ビジュアルスクリプト画面を開くと、C++フローを表示します。同じオブジェクトにVisual Scriptもある場合は上部で切り替えます。登録済みのC++スクリプトを持つオブジェクトを選択してください。

- 処理の選択で登録した初期化、毎フレーム更新、イベントなどを切り替えます。
- ノードを選ぶと説明、対応するC++関数、実行回数、最終フレームが見えます。検索は名前・ID・説明・関数名を対象にします。
- Ctrl+ホイールでズーム、中ボタンドラッグで移動、全体表示で表示範囲を合わせます。
- 再生中、実際に通過したノードが水色で光ります。実行履歴のクリックやエラー箇所ボタンから対象ノードへ移動できます。
- C++設定・実行時の値にはHP、スコアなどの公開値を表示します。閲覧はゲーム処理やノードの再評価を行いません。
- C++ファイルを開くボタンでソースを開きます。実行済みの明示的マーカーにはソース行も表示します。

フローは表示専用です。ロジックはC++を変更して再ビルドします。ノードの線は登録された制御・呼び出しの関係を表し、ノード単位ステップや通常のVisual Script編集とは別の表示です。

### 自作C++の詳細フローを追加する

`NativeScriptFlow`のsectionsに表示ノードと接続を定義し、`ScriptRegistry::Register<T>(id, name, defaults, flow)`の第4引数で登録します。各ノードは全セクションを通して一意のIDを持ちます。例：

```cpp
EngineAPI::NativeScriptFlow flow;
flow.sourceFile = "Source/Scripting/MyScript.cpp";
EngineAPI::NativeFlowSection section{"update", "更新処理", {}, {}};
section.nodes = {
    {"Update", "毎フレーム", "更新イベント", "Update", "イベント", 0, 0},
    {"move", "自機の移動", "入力に応じて移動する", "Update", "移動", 340, 0}
};
section.links = {{"Update", "move", ""}};
flow.sections.push_back(std::move(section));
```

`Update`などのコールバック名と同じIDのノードは自動記録します。内部処理は、その処理を行う直前に`game.Trace("move")`を呼びます。記録時にソースのファイルと行番号も取得します。条件が成立したときだけ光らせるには、マーカーをif文の内側に置いてください。

詳細を登録していない型にはライフサイクル概要を表示します。詳細フローは登録メタデータから構成され、任意のC++ソースの全構文を自動変換する機能ではありません。既存の3引数Registerはそのまま利用できます。

履歴はコンポーネントごとに最大512件を保持します。履歴の記録停止・消去は診断情報だけに作用します。実行時の型・設定・フローはシーン保存やPrefab生成の形式を変えません。フローの登録時に重複ID、未知の接続先、範囲外の配置を検証し、不正な型の登録を拒否します。

## ゲーム構成のシーン遷移

`game.Scenes().Next(error)`、`GoTo(sceneGuid,error)`、`Restart(error)`を利用できます。GUIDと順序はResources/GameProject.jsonから取得し、エディターからの再生では未保存のシーン・Visual Scriptを固定した実行用データを使います。呼び出しは遷移を予約し、次の安全なフレーム境界で反映します。不明なGUID、最後のシーンでのNext、同一フレームの重複要求はfalseとエラーを返し、現在のシーンを保持します。`game.Scenes().Current()`で現在のGUIDを取得できます。

Visual ScriptのNextScene／GoToScene／RestartSceneも同じ判定を使います。GoToSceneの設定名は`SceneGuid`です。既存の`ChangeScene(path,error)`も使用できます。画面操作・保存・実行の詳細は[ゲーム構成ビュー](../Editor/GameComposition.md)を参照してください。


## ゲームUIのフォント・文字装飾

`GameContext`へ`SetTextColor`、`SetTextFont`、`SetTextOutline`、`SetTextShadow`、`SetTextAppearance`を追加しました。Text / Buttonの設定を検証して一括反映し、失敗時は変更せずエラーを返します。Visual Scriptにも同じ操作を公開しています。設定例・フォント登録・保存形式・制限は[テキスト装飾](../Editor/TextStyling.md)を参照してください。


## Visual Scriptの公開変数と個別設定

`VisualScriptEdit::ConfigureVariable`と`RenameVariable`で共通定義を編集し、`VisualScriptParameterEdit`で各GameObjectの初期設定を編集できます。設定の検証・プレビュー・競合検出はAIのJSON編集と共通です。[公開変数の操作とAPI](../Editor/PublicVariables.md)に設定例を記載しています。

## 共通キャラクター移動

`game.Character()`で自分の`CharacterMotorComponent`を取得し、`SubmitMove`、`RequestJump`、`SetJumpHeld`、`RequestDash`、`SetControlsEnabled`、`AddExternalVelocity`を呼び出せます。入力要求をスクリプト更新後の共通物理処理で反映します。Visual Scriptも同じAPIを利用します。設定、受付成功と実行イベントの違い、標準自動入力との併用は[操作テンプレート](../Editor/GameplayTemplates.md)を参照してください。

## Visual Scriptの状態管理

`game.StateMachine()`で自分のVisualScriptComponentを取得し、`RequestState(id,error,priority)`、`IsCurrentState(id)`、`GetCurrentStateId()`、`GetStateTime()`を利用できます。実行時の状態管理・検証はVisual Scriptと共通です。状態定義は通常のグラフ編集APIで作成できます。[使い方と実行規則](VisualScriptStates.md)を参照してください。

## C++／HLSLによるシェーダー作成

`EngineAPI::MaterialShaderBuilder`と`CG2_MATERIAL_SHADER`で、JSONなしにコードから材質を登録できます。Inspectorでの適用・個別設定・保存はグラフと共通です。[コードシェーダーの使い方](../Graphics/CodeShaders.md)を参照してください。

## 編集できる目的別処理

`VisualScriptEdit::DefineBehavior` と `CallBehavior` で、公開設定・ライフサイクル・内部グラフを持つ処理を定義／呼び出せます。`InGraph(behaviorId)` で内部も同じ編集APIから変更できます。C++／AI共通の検証・差分・競合検出を利用します。[目的別ノードと共有アセット](VisualScriptBehaviors.md)を参照してください。

## 配置したアセットの改造と保存

`AssetCustomizationService` は自分用の編集への分離、差分、数値設定の公開、書き込みなしの保存プレビュー、一括保存をエディターと共用します。[アセット改造の使い方](../Editor/AssetCustomization.md)を参照してください。
