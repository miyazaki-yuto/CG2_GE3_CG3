# Prefab編集・適用・復元

## エディターでの操作

Prefabのルートまたは子を選択し、Inspectorの **Prefabを開く** を押すと、そのPrefabだけを編集するモードに入ります。Hierarchyの右クリックにも **Prefabを編集** があります。Scene View・Hierarchy・Inspectorで階層、コンポーネント、公開変数を編集し、上部の **保存** または Ctrl+S で `.prefab` へ保存します。

**シーンへ戻る** は元シーンの未保存内容・選択・カメラ・履歴を復元します。保存していないPrefabの編集もアプリ実行中は保持し、同じPrefabを再度開くと続けられます。**変更を破棄／外部を再読込** は確認後にファイルを読み直します。編集中にPrefabのファイルが変わると、保存を拒否して編集内容を保持します。Prefab編集用Sceneの Start / Update は実行せず、再生操作も無効にします。

Prefabの階層にはルートが1つ必要です。追加したオブジェクトはそのルートの子にしてください。複数ルート・無効な参照・循環した階層などは保存前に検証します。

## シーン上の個別変更

- **Prefabから更新**: 最新の元データを取り込み、個別変更を残す。
- **全変更をPrefabへ適用**: 配置以外の変更を元データの既定値へ反映する。
- **全変更を復元**: 配置以外の個別変更を解除する。
- **Prefab接続を解除**: 現在の値・階層を保って通常のGameObjectにする。
- **変更点を表示・選択**: 元Prefabと個体の値を比較し、チェックした項目だけ適用／復元する。

位置・回転とルートの並び順はシーン上の配置として保持します。適用するには変更一覧で明示的に選択してください。ルートを別の親へ移す操作もシーンの配置として扱います。

Transform、色、描画設定、公開変数などの項目を右クリックすると、その項目の適用・復元・同じ値の個別固定ができます。コンポーネント見出しの右クリックは、そのコンポーネント内の変更をまとめて操作します。変更した項目には金色の印を表示します。その他のシリアライズ可能な項目も変更一覧とAPIから扱えます。

通常は保存時の値の差から変更を記録します。同じ値でも以降はPrefabから継承したくない場合は **現在の値を個別設定として固定** を使用します。Visual Script公開変数は既存の上書き状態も引き継ぎます。

子の追加・削除、コンポーネントの追加・削除、親変更・並べ替えも記録します。元データから対象が消えた上書きは **未適用** として残し、変更一覧から明示的に解除できます。対応するGameObjectの実体と実行時IDは更新時も保持するため、シーン外部からの参照はそのまま追従します。元から削除された対象のIDは参照切れになります。

## 保存・Undo・複数シーン

`.prefab` は元データを、シーンJSONは固定ID・基準データ・個別変更を保持します。旧ファイルの識別子は移行時に補完します。同種の複数コンポーネントも固定IDで区別します。

適用・復元・保存を1回のUndoへまとめます。Prefabへ書き込んだ操作のUndo／Redoは、シーンとファイルを一緒に戻します。外部でファイルが変わっている場合は上書きせず停止します。ファイルは一時ファイル経由で置換します。

ロード済みの別シーンにも上書きを残して反映し、変更後のシーンは未保存として扱います。シーンファイルは自動保存しません。未ロードのシーンは次回の切り替え時に同期します。外部ファイル変更は内容の版でも検出し、壊れたファイルを読み込んだ場合は現在の個体を保持します。

## Visual Script

Prefabに保存されるのは割り当てと公開変数の既定値です。グラフ本体は `.vscript` へ別に保存します。共有グラフを編集するとほかの利用者にも影響するため、Prefab編集モードのInspectorには **このPrefab用にスクリプトを複製** を用意しています。複製は新しいファイルを作り、既存のファイルを上書きしません。

## 共通API

`EngineAPI.h` または `PrefabEdit.h` を使用します。AI用JSONとC++は `PrefabManager::PreviewEdit / PreviewPatch / CommitEdit` の同じ判定を利用します。

```cpp
std::string error;
const auto context = EngineAPI::PrefabEdit::Describe(prefabs, *root, error);
// context: baseRevision, changes[].id/path/property/label, prefab/instance, placement, unapplied
PrefabManager::Preview preview;
std::vector<PrefabFileChange> files;
if (EngineAPI::PrefabEdit::Plan(prefabs, scene, *root,
        PrefabManager::EditOperation::Revert, selectedChangeIds, preview, error)) {
    // プレビューには変更を加えず、確認後にまとめて反映する。
    EngineAPI::PrefabEdit::Commit(prefabs, scene, preview, files, error);
}
```

JSONはInspectorの **Prefab編集API（C++／AI共通）** へ貼り付け、検証・プレビュー後に一括適用できます。

```json
{
  "operation": "apply",
  "baseRevision": "Describeで取得したbaseRevision",
  "changes": ["選択した変更点のid"]
}
```

operation は `apply` / `revert` / `unpack`。changes省略または空配列は配置以外の全変更です。プレビュー後に個体・元ファイルが変わった場合は拒否します。外部シーンのGameObject参照を元Prefabへ持ち込む適用も拒否します。ゲーム実行中・ブレークポイント保持中は編集できません。

エディター外のツールでCommitする場合、戻されたfilesと変更前後のシーンスナップショットを `EditorHistory::CommitFiles` へ渡すとUndoを構築できます。ロード済みシーンへの反映には `SceneDocumentManager::RefreshPrefabDocuments` を呼びます。

## 現在の範囲

通常のPrefab階層を対象とします。別Prefabとの接続を持つ階層の入れ子とPrefab Variantは対象外です。ネストした接続があれば保存を拒否し、接続解除を案内します。通常の子階層・複数コンポーネント・公開変数の上書きは対応します。

未保存のPrefab編集の保持はアプリ実行中のメモリ内です。終了前に保存してください。新規アセット作成（Prefab／スクリプト複製）のUndoはシーン上の割り当てを戻し、新規アセットファイルは残します。既存Prefabの適用・保存ではファイル内容自体もUndoします。
