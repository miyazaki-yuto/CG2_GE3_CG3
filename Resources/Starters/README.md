# ゲームスターター

- `Action2D/Game.starter.json`: ジャンプ、足場、ゴール、リトライ。
- `Action3D/Game.starter.json`: 移動、カメラ、敵、HP、被弾、ゲームオーバー。

アセットブラウザーでGame.starter.jsonを開き、「ゲーム構成の末尾へ登録して起動シーンを開く」を押してください。別フォルダーへ複製して使うこともできます。

Enemy.prefabを配置するとInspectorに設定ガイドが表示されます。Playerタグのある対象を指定し、速度・HPを変更して「変更を確認」→「まとめて適用」、続いて「このアセットだけテスト」で追従と被弾を確認できます。

詳しい操作と制約は `Source/Editor/Coauthoring.md` を参照してください。すべて通常の編集可能なアセットです。
