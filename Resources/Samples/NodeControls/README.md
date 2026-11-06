# ノードで学べる操作サンプル

アセットブラウザーでResources/Samples/NodeControlsを開いてください。現在のMain Sceneやゲーム構成は自動で置き換えません。

| フォルダー | 開くシーン | 内容 |
| --- | --- | --- |
| TopDown2D | TopDown2D_Test.json | 見下ろし移動 |
| Platformer2D | Platformer2D_Test.json | 横移動とジャンプ |
| Movement3D | Movement3D_Test.json | 三人称移動とジャンプ |
| FirstPerson3D | FirstPerson3D_Test.json | マウス視点の一人称移動 |

1. _Test.jsonを開いて「選択シーンから再生」します。
2. WASDで移動、Shiftでスプリント、Spaceでジャンプ、Qでダッシュします。見下ろしにはジャンプを接続していません。ゲームパッドも使えます。
3. 一人称はゲームビューをクリックして視点操作を開始し、Escで解放します。
4. 停止後、プレイヤーを選びVisual Scriptを開きます。関数をダブルクリックして入力・速度・ジャンプ・ダッシュ・カメラ・イベントの計算を確認できます。
5. 移動速度などはInspectorの公開変数、キーは内部の入力ノードで変更します。「状態とイベント」で着地の判定を確認し、最上位の着地受信へSEなどを接続できます。
6. 同名.prefabを別シーンへドラッグすると再利用できます。同じサンプル内のシーンとPrefabは同じ_Controls.vscriptを共有しています。個体だけを改造する場合は「自分用に改造」を使ってください。

原本はResources/Templates/Controlsにあります。作成画面は原本を読み、出力先専用のスクリプト・イベント・ガイドを作成します。サンプル同士のイベントや実行変数は独立しています。

詳細はSource/Editor/NodeControls.mdを参照してください。_Eventsはイベントの定義、_Guideは設定先と説明であり、操作の計算は_Controls.vscriptに保存されています。
