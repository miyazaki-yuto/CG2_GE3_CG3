# Main Scene：スプリント中の画面端ブラー

ゲーム構成の1番目（MainScene.json）のFirstPerson3Dに接続しています。
ゲームビューをクリックし、WASDで移動しながらSprint（標準Shift／L3）を保持します。
Qのダッシュでは再生しません。

Visual Scriptの「スプリント中の画面端ブラー」グループには、毎フレームの入口と
「スプリント中に画面端をぼかす」の目的別ノードがあります。
共有元は `Resources/VisualScripts/Behaviors/SprintScreenBlur.vscript` です。

- ノード上でカメラ、強さ、入る時間、戻る時間を調整できます。
- スプリント判定はCharacterMotorの確定した状態を使います。歩行、停止、壁で移動できない場合は表示しません。
- キー変更は移動側のSprint入力ノードだけで行います。
- 保持式の効果なので、長時間走っても再生し直しません。止まると指定時間で解除します。
- 「内部の処理を開く」で開始・更新・終了・中断の通常ノードを編集できます。
- 「自分用にコピー」を使うと、この呼び出し用に内部処理を分離できます。
- 画面処理は既存のDashEdgeBlur.shadergraph.jsonを使い、中央とUIを保護します。
- ブラーはゲーム用カメラだけに適用し、シーンビューには表示しません。

サンプルでは既存の見た目を維持し、強さ1、入る時間0、戻る時間0.22秒、Player Camera指定です。
シーンの保存で呼び出し設定を保存します。内部の共有処理を変更した場合は共有スクリプトも保存します。

詳細は [VisualScriptBehaviors.md](VisualScriptBehaviors.md) を参照してください。
検証は `Tools/Team/TestBehaviors.ps1 -Gpu`。従来の `TestDashEdgeBlurSample.ps1 -Gpu` も同じ検証を呼び出します。
