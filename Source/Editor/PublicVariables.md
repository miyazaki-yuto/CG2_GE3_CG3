# Visual Scriptの公開変数・個別設定

グラフに共通の初期値を定義し、GameObjectごとの初期設定をインスペクターから変更できます。Float・Boolean・Vector3・GameObjectに対応しています。

## 公開する

1. 対象のビジュアルスクリプト画面で「変数」を開きます。
2. 変数を追加するか、既存の変数の「インスペクターに公開」を有効にします。
3. 「公開設定」で表示名・説明・カテゴリ・編集刻みを指定します。Floatは最小値・最大値も設定できます。
4. グラフを保存します。

変数名はノードから参照する名前、表示名はインスペクターに表示する名前です。名前の変更では既存の変数ノードを更新し、固定IDは維持します。別の変数として削除・追加した場合は別のIDになります。

Floatの範囲は有効な初期値を含む必要があります。初期値と範囲をまとめて変更する共通APIでは、同じ編集パッチ内で両方を指定できます。最小値・最大値はFloat用です。Boolean・Vector3・GameObjectへ型を変更すると範囲指定を外します。変数の型を変更した場合は、対応する取得・設定ノードの型も合わせてください。

## 個体を設定する

ヒエラルキーでGameObjectを選び、インスペクターのVisual Scriptにある「公開変数」を編集します。

- `*`は、そのGameObjectに個別設定があることを表します。
- 「戻す」はその項目の上書きを削除します。「全て既定値へ」は全項目の上書きを削除します。
- 表示値が同じでも、明示的に設定した値は上書きとして保持します。
- 「グラフの初期値」「Prefabから継承」「個別設定」で、現在の値の由来を表示します。
- 説明は項目にマウスを重ねると表示します。
- Floatは範囲指定時にスライダー、それ以外はドラッグ入力です。スライダーも編集刻みに合わせます。Vector3はXYZ入力、Booleanはチェックボックス、GameObjectはシーン内の対象選択です。
- ドラッグ1回、項目のリセット1回、一括適用1回を、それぞれ1回のシーンUndoで戻せます。

グラフの「保存」は共通の定義を保存します。個別設定はシーンを保存するか、ゲーム構成の「すべて保存」で保存します。グラフの編集Undoと、インスペクターのシーンUndoは別です。

## 継承とPrefab

値の優先順位は「グラフの初期値 → Prefabの設定 → 個体の設定」です。

例えばグラフが1、Prefabが2、個体が5の場合は5を使います。個体の「戻す」では2へ戻ります。Prefabを3へ更新すると、未上書きの個体は3になり、5を指定した個体は5を維持します。

Prefabを保存する際は、その階層の有効な設定をPrefabの基本設定へ保存します。更新時は各オブジェクトの識別IDで個別設定を対応付けるため、子の名前を変更しても追跡できます。階層内のオブジェクト参照は生成・更新時に対応する実体へ付け替え、外部のシーン内オブジェクトへの個別参照は更新時に保持します。

削除された変数、非公開になった変数、型の不一致、範囲外、存在しないオブジェクト参照は「未適用の設定」に理由を表示します。値を消さずに保持し、有効な継承値へ戻して実行します。不要な個別設定はこの表示から削除できます。継承元の不正な設定は元Prefabまたはグラフ側で修正してください。

## 初期設定と実行時の値

実行開始時にグラフの初期値、Prefabの値、個体の値、オブジェクト参照を反映し、その後にStartイベントを実行します。グラフ再読み込み時の初期化にも同じ処理を使います。

設定値とゲーム中の状態は、次のように分けてください。

```text
MaxHP：公開する最大HP
HP：ゲーム中に減る内部変数

開始したとき → MaxHPを取得 → HPへ設定
```

開始時にHPへ固定値を入れると、公開した設定値は使われません。敵などの処理では、公開した最大HPを取得して現在HPを初期化してください。

範囲制限は初期設定に適用します。実行中の通常の変数設定ノードを自動でClampする処理は追加していません。

再生中・ブレークポイントでノードを保持している間は初期設定を編集できません。インスペクターの「実行時の値」は読み取り専用です。再生停止では元の編集用設定へ戻し、消費したHPなどを設定へ書き戻しません。

## AIとC++の共通API

共通定義の変更には従来の`EngineAPI::VisualScriptEdit`を使います。`ConfigureVariable(name, metadata)`で公開情報、`RenameVariable(oldName, newName)`で名前を変更できます。JSON命令は`set_variable_definition`です。数値の既定値は既存の`set_variable`で変更します。

個別設定は別のパッチとして扱います。インスペクターの「個別設定の編集API」で設定JSONをコピーし、編集JSONを貼り付け、検証・プレビューしてから一括適用します。キャンセルは設定を変更しません。コピーした情報の`baseRevision`と`graphRevision`を編集JSONへそのまま入れます。

```json
{
  "schemaVersion": 1,
  "baseRevision": "設定JSONのbaseRevision",
  "graphRevision": "設定JSONのgraphRevision",
  "operations": [
    { "op": "set_initial_value", "variable": "Speed", "value": 5.0 },
    { "op": "set_initial_value", "variable": "CanShoot", "value": false }
  ]
}
```

`variable`は名前または固定IDです。GameObjectの値はIDの10進文字列、未設定は`null`で指定します。`reset_initial_value`と`reset_initial_values`でリセットできます。グラフ仕様JSONと個別設定コンテキストへJSON Schemaも出力します。

```cpp
#include "EngineAPI.h"

std::string error;
EngineAPI::VisualScriptParameterEdit edit(script);
edit.Set("Speed", VisualScriptParameterValue::Float(5.0f))
    .Set("CanShoot", VisualScriptParameterValue::Boolean(false));

VisualScriptComponent::ParameterPreview preview;
if (edit.Preview(script, preview, error)) {
    // preview.changesを確認する。
    script.ApplyParameterPatch(preview, error);
}
```

単一項目は`SetInitialValue`、`ResetInitialValue`、`ResetInitialValues`でも操作できます。設定用APIは編集モード向けです。C++から直接適用した場合はエディターのUndo履歴を操作しません。エディターで1回のUndoにまとめたい場合は、編集JSONをインスペクターへ取り込んで適用してください。

型・範囲・公開状態・参照先を検証し、全操作が通った場合だけ反映します。プレビュー後の個別設定、グラフ、スクリプトパス、外部ファイルの変更を検出すると適用を拒否します。一括適用は1024命令まで、インスペクターの貼り付け欄は16383バイトまでです。

## 保存形式と互換性

グラフは形式4で、変数の固定IDと`metadata`を保存します。形式1〜3も読み込め、旧変数のIDは同じ内容から決定的に補完します。旧GameObject参照変数は公開状態として読み込み、既存の参照を移行します。グラフ保存後はそのIDを固定して保持します。

シーン／PrefabのVisual Scriptコンポーネントには`parametersJson`を追加します。内容は`overrides`、`prefabDefaults`、Prefab GUID、対応付けIDです。実行時変数は保存しません。GameObjectにはPrefab更新用の`prefabObjectId`を追加します。従来の`objectReferences`も互換用に維持します。既存のシーン形式2を変更せず、追加項目がないファイルは従来どおり読み込みます。
