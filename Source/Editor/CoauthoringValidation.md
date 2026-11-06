# 共同制作機能の検証

## ビルド

`Tools/Team/Build.ps1 -Configuration <構成> -SkipValidation` でDebug / Development / Release（x64）のビルド成功を確認しました。コミット・プッシュは行っていません。

## 検証した内容

- `TestCoauthorCore.ps1`: 型付きイベントの必須項目・型検証、固定IDでのピン並べ替え、同時Delayのペイロード分離、対象削除、同期・非同期の32段連鎖制限、実際の条件値の記録、個体ごとの設定、目的別処理のカラー、ガイドの保存、古いシーン世代へのプレビュー適用拒否。
- `TestCoauthorWorkflow.ps1`: 2種類のスターター作成、敵Prefabの複数配置、個別設定、Prefabのコンポーネント継承値への復元、同じ種類の複数コンポーネントの固定ID保持、まとめたUndo/Redo、独立テストでの追従・被弾・死亡・リセット、編集データの維持、必要コンポーネント追加のUndo、改造版の別シーンでの再利用、未保存シーンの使用先検索、三者比較、保存直前の競合、スターターGUID再割り当て・上書き拒否、実際のImGuiガイド/イベント画面。
- `TestCoauthorGpu.ps1`: 独立テストをGPUで描画し、被弾色の画素変化、リセット/停止、元シーン不変、D3D12エラーなしを確認。
- 既存回帰: `TestAssetCustomization.ps1`、`TestBehaviors.ps1 -Gpu`、`TestVisualScriptInputBindings.ps1`、`TestVisualScriptExperience.ps1`、`Test.ps1` を実行して成功。

テスト用データは `.local/Tests` の独立フォルダーへ作成します。実際のサンプルは `Resources/Starters/Action2D`、`Action3D` へ配置しました。旧シューティングの削除時には、MainSceneの旧シーン呼び出し専用オブジェクトも削除しています。

## 全体検証で残っている項目

`--validate-project` は、今回の追加範囲外の既存ファイルに `.meta` 不足を21件報告します。内訳はフォント1件、Generated内のシェーダーグラフ4件、既存Visual Script16件です。今回作成したスターターに関するエラーはありません。元ファイルのGUIDを推測して新しい.metaを作ることは避け、既存データは保持しています。

作業前からある `VisualScriptEditor.cpp` 末尾の空行は保持しています。そのため、作業ツリー全体の `git diff --check` にはこの既存の指摘が残ります。

## 現在の範囲

- ガイドと調整画面は、公開変数・目的別処理の公開設定と、CharacterMotor / PlayerCameraRig / Colliderの対応項目を共通APIで編集します。
- 独立テストではLightと任意のNativeScriptを除外し、ファイル保存・ロード・シーン変更・共有変数への書き込みを禁止して理由を表示します。選択階層・生成Prefab・指定環境だけを更新します。
- チーム用スターターの登録は保存済みの構成が対象です。モデル・画像・材質など、コピーしない素材は既存GUIDの共有参照として依存一覧へ表示します。すべてのバイナリ素材を含む配布用アーカイブは作成しません。
- イベントのフィールド削除・型変更に対する自動修復や、共有変更の自動マージは行いません。未適用の理由を表示し、明示的な修正・別名保存・再読み込みで解決します。
