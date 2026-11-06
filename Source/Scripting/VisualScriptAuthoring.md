# Visual Script：共通編集API・ファイル同期

AIとユーザーの共通APIです。C++の`EngineAPI::VisualScriptEdit`も同じJSON命令と検証・適用処理を使用します。[C++ APIの使い方](EngineAPI.md)も参照してください。

## エディターで使う

1. 対象のGameObjectを選び、ビジュアルスクリプト画面の **スクリプト編集・ファイル同期** を開きます。
2. **仕様JSONを書き出す...** でノード仕様を出力します。全120種類の表示名・説明・入出力ピン名・型・設定項目・初期値に加え、編集命令のJSON Schemaが含まれます。
3. **現在のグラフJSONを書き出す...** で編集対象を出力します。ノードID、設定、名前付き接続、変数、`baseRevision`、スクリプトのパス、所有者、シーン内のオブジェクト、入力アクション名、オブジェクト参照の割り当てを確認できます。
4. この2つをAIへ渡し、`VisualScriptAuthoringPatch`形式の編集JSONを作ってもらいます。
5. **編集JSONを読み込む...** または **貼り付け** で取り込み、**検証・プレビュー** を押します。まだグラフは変更されません。
6. 追加・削除・設定変更・接続の置き換えを一覧で確認し、**一括適用** を押します。追加ノードは緑、変更ノードは青の枠で表示されます。**Ctrl+Zを1回**で全変更を戻せます。
7. 画面上部の **保存** で`.vscript`へ保存します。適用だけではファイルを上書きしません。

`baseRevision`は最新のグラフJSONにある値をそのまま使ってください。ノードの配置を含め、プレビュー後に変更があれば適用を拒否します。元のゲームロジックを維持したい場合は「既存ノードの設定だけ変更」など、変更対象をAIへ明示してください。

## 編集JSONの例

次の例は「毎フレーム、自分をZ方向へ毎秒3移動する」処理を追加します。`baseRevision`を実際の値に置き換えて使用します。既存グラフの処理は削除しません。

```json
{
  "schemaVersion": 1,
  "baseRevision": "現在のグラフJSONからコピーする",
  "operations": [
    {
      "op": "add_node",
      "ref": "tick",
      "type": "EventUpdate",
      "position": [80, 80]
    },
    {
      "op": "add_node",
      "ref": "move",
      "type": "Translate",
      "position": [400, 80],
      "parameters": {
        "Movement": [0, 0, 3],
        "PerSecond": true
      }
    },
    {
      "op": "connect",
      "from": { "node": "tick", "pin": "EventUpdate.Next" },
      "to": { "node": "move", "pin": "Translate.Execution" }
    }
  ]
}
```

既存ノードは`"node": 4`のようにIDで指定します。新規ノードは`ref`を付け、同じ編集JSONの後続命令からその名前で参照できます。ピン名は`Branch.True`のような型付きの名前か、`True`のような短い名前を使います。型付きの名前はノードの種類も検証します。表示用の日本語やピン番号は編集APIでは使いません。

例えば移動ノードの設定は、内部の`vectorValue`ではなく`Movement`、`boolValue`ではなく`PerSecond`で指定します。設定名・ピン名は大文字小文字を区別します。初期値はエンジンが通常のノード追加に使用する値と共通です。

| 命令 | 必須項目 | 内容 |
|---|---|---|
| `add_node` | `ref`, `type` | ノード追加。任意で`name`, `position`, `parameters`を指定 |
| `remove_node` | `node` | ノードと、それに接続している線を削除 |
| `set_node` | `node` | `name`や`position`を変更 |
| `set_parameter` | `node`, `parameter`, `value` | 意味のある設定名で値を変更 |
| `add_variable` | `name`, `type` | 変数追加。任意で`value`を指定 |
| `set_variable` | `name`, `value` | 変数の初期値を変更 |
| `remove_variable` | `name` | 変数削除。最終結果に参照が残る場合は検証エラー |
| `connect` | `from`, `to` | 名前で接続。既存線の置き換えには`replace: true`が必要 |
| `disconnect` | `to` | 指定した入力ピンの接続を解除 |
| `remove_link` | `link` | 接続線のIDを指定して削除 |

変数型は`Boolean`、`Float`、`Vector3`、`GameObject`です。GameObject変数の初期値は`null`にし、実際のオブジェクト割り当てはコンポーネントのインスペクターで設定します。割り当てはシーン側のデータです。

キー設定は`"Key": "W"`、`"Key": "Space"`、`"Key": "F1"`などを使用できます。0〜255の仮想キー番号も受け付けます。対応名は仕様JSONの`supportedKeyNames`を参照してください。

省略したノード配置は、既存ノードの下へ並べます。適用後は追加・変更したノードへ移動でき、既存の整頓機能も使用できます。

## 検証とUndo

- JSONの文法、重複キー、未知の命令や設定名、型、ID、数値範囲、変数参照、ピン名、接続型、自己接続、循環、既存線の置き換えを確認します。
- グラフのコピーへ全命令を実行し、最終結果が有効な場合だけ適用します。途中で失敗した場合、元のグラフやIDカウンターは変更されません。
- データノードを評価したり、Prefab・音声・セーブなどのゲーム処理を実行して検証することはありません。アセットの存在や実行時の入力値による失敗は、実行時デバッグで確認します。
- ブレークポイントで実行スタックを保持している間は、検証・適用・保存・再読み込みをロックします。仕様や現在の状態の書き出しは読み取り専用です。
- 再生中の手動適用・再読み込みは、このスクリプトの実行時変数、タイマー、音声を初期化します。編集モードでの使用が基本です。

上限は1グラフ4096ノード・16384接続・1024変数、1編集JSON4096命令、JSONファイル16MiBです。レイアウト座標は±1,000,000以内です。`fnv1a64`の版情報で変更を検出します。

## 外部編集と競合

選択中のスクリプトファイルを約1秒間隔で確認します。

- 編集モードで未保存の変更がなければ、外部で保存された`.vscript`を自動反映します。反映は1回のUndoで戻せます。
- 未保存の変更がある場合は自動反映せず、競合を表示します。**外部版を読み込む（ローカル変更を破棄）**か、**ローカル版で上書き保存**を選択できます。
- 未保存の変更を単純に破棄して読み直したい場合は、パネル内の **未保存変更を破棄して読み直す** を使用します。
- 外部JSONが壊れている、ファイルが削除された、読み取りに失敗した場合は、現在のグラフを保持します。
- 保存時とプレビュー適用時にもファイルの版を再確認します。ファイルの時刻だけではなく内容を比較します。
- 再生中は自動反映しません。

既存の形式1〜6を読み込めます。保存時は形式6のJSONを一時ファイルへ書き出し、完成したファイルと置き換えます。保存済みのノード名も維持します。

## C++ API

`VisualScriptAuthoring`はImGuiやゲーム実行を必要としません。

```cpp
std::string catalog = VisualScriptAuthoring::ExportCatalog();
std::string context = script.ExportAuthoringContext();

VisualScriptAuthoring::Preview preview;
if (script.PreviewAuthoringPatch(patchJson, preview)) {
    // preview.changesを表示・確認する。
    script.ApplyAuthoringPatch(preview);
}
```

稼働中のコンポーネントには上のAPIを使用してください。ファイルの版と実行ロックも確認します。UI側は適用前のグラフを1件のUndoとして記録しています。

オフラインのグラフ処理には`VisualScriptAuthoring::PreviewPatch()`と`Apply()`を使用できます。こちらはファイル保存やUndo履歴を自動管理しません。


変数の公開情報・固定ID・GameObjectごとの個別設定に対応しました。グラフ編集には`set_variable_definition`、個別設定には専用の一括編集パッチを使います。[公開変数と個別設定](../Editor/PublicVariables.md)を参照してください。

コメント枠・グループ化も共通編集APIから操作できます。[操作と保存形式](VisualScriptComments.md)を参照してください。

[関数・ローカルサブグラフの使い方](VisualScriptFunctions.md)も参照してください。
