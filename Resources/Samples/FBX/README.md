# FBXアニメーションのサンプル

AnimationDemo.jsonをアセットブラウザーから開いて再生してください。

- 1：Idle（待機）
- 2：Walk（歩行）
- 3：Attack（攻撃）。終了後はIdleへ戻ります。

右のキャラクターは、同じモデルを共有しながら独立したアニメーションを再生します。AnimatedDummy.prefabをシーンへ配置して再利用できます。AnimationControls.vscriptは通常の編集可能なノードです。Enemy.fbx.metaのmodelImportに単位・クリップ設定を保存し、Walkはアニメーション専用のMotion.fbxから取り込んでいます。

モデルを選択して「モデル・アニメーション設定」を開くと、保存前のプレビュー・クリップ分割・画像の対応付け・再取り込みができます。詳細はSource/Editor/FbxImport.mdを参照してください。現在のゲーム構成とMainSceneは変更していません。

Enemy.fbx / Motion.fbx / Static.fbxは本エンジン用に作成した手続き生成のテスト素材です。CC0-1.0として利用できます。製品用のホラーキャラクターではありません。
