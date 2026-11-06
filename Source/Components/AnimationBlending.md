# アニメーションの遷移とブレンド

## Visual Scriptで使う

状態ノードの「開始時」から「アニメーションへクロスフェード」を呼びます。
対象はModelRendererを持つGameObjectです。モデルが子のVisualオブジェクトにある場合は、その子を指定します。

```text
待機：開始時 → Idleへクロスフェード（0.15秒・ループ）
移動：開始時 → Walkへクロスフェード（0.15秒・ループ）
攻撃：開始時 → Attackへクロスフェード（0.08秒・単発）
Attackのアニメーション終了 → 待機へ状態変更
```

同じクリップへの要求では、再開始を指定した場合だけ時間を戻します。
ブレンド秒数0は即時切り替えです。開始位置は0〜1の正規化した位置です。
途中で別の要求を出すと、その時点の表示姿勢から新しい遷移を開始します。

| ノード | 主な入力・出力 |
|---|---|
| アニメーションへクロスフェード | 対象・秒数・速度・開始位置。成功／失敗と再生要求ID |
| アニメーション状態を取得 | 再生中・ループ・時間・長さ・進行率・遷移中・ブレンド割合・速度・要求ID・クリップ番号 |
| 指定のアニメーションか | 設定したクリップ名との一致 |
| アニメーション速度を設定 | 対象・再生速度 |
| アニメーション遷移完了 | 新しい姿勢の割合が100%になった時点 |
| アニメーション終了 | 単発クリップが末尾に達した時点 |
| 速度でアニメーションをブレンド | 対象・速度パラメーターと3クリップの混合 |

クリップ名はInspectorの一覧で確認できます。Visual Scriptの値の型には文字列がないため、
再生名による分岐には「指定のアニメーションか」を使います。

終了・遷移完了イベントは、クリップ名を空にするとすべてのクリップを受信します。
従来の出力ピン番号は維持し、末尾に再生要求IDを追加しました。
内部では64bitの要求IDを照合し、停止・別クリップへの割り込み・モデル差し替えで古くなったイベントを破棄します。
短いクリップがブレンドより先に終わった場合も、終了と遷移完了をそれぞれ1回発生させます。

## 速度による混合

「速度でアニメーションをブレンド」の設定例：

- 3クリップ：`Idle|Walk|Run`
- しきい値：`0, 2, 5`
- 入力の値：「移動状態を取得」の速度出力
- ループ：有効
- 再開始：無効

毎フレームこのノードを呼びます。値を変更しても歩行周期を維持します。
隣り合う2クリップを混ぜ、クリップの長さに応じた共通の正規化位相で再生します。
しきい値は昇順かつ重複なしにします。C++ APIは最大32サンプルに対応します。

## Inspectorと保存

ModelRendererの「保存する初期設定」で、初期クリップ・再生開始・ループ・速度・既定ブレンド秒数を編集します。
変更はUndo、シーン、Prefabに含まれます。旧シーンのanimationNameなどは初期設定として読み込みます。

「遷移先クリップ」と「クロスフェードを確認」でプレビューできます。
速度ブレンド用のクリップ・しきい値・値も同じ画面で確認できます。
プレビューでは姿勢と時間だけを更新し、ゲームのStart／Updateや終了イベントを実行しません。
プレビューの再生時間・現在クリップ・遷移中の姿勢は保存内容へ反映しません。
再生中とブレークポイントで停止中は、編集用プレビューと設定変更をロックします。

## C++と共通編集API

```cpp
AnimationPlayOptions options;
options.blendSeconds = 0.15f;
options.speed = 1;
options.loop = true;
options.restart = false;
options.startNormalized = 0;
renderer.CrossFade("Walk", options, error);

// 初期設定の既定秒数・速度・ループを使う呼び出し
renderer.CrossFade("Walk", error);

std::vector<AnimationBlendSample> samples{{"Idle", 0}, {"Walk", 2}, {"Run", 5}};
renderer.BlendAnimation1D(samples, speed, options, error);
const auto& state = renderer.GetAnimationPlayer();
```

AIとC++のグラフ編集は既存のVisualScriptEditを使います。
CrossFadeAnimationの主な設定名はAnimation、BlendSeconds、PlaybackSpeed、StartNormalized、Loop、Restartです。
BlendAnimations1DはClips、Thresholds、Parameter、BlendSeconds、PlaybackSpeed、Loop、Restartを公開します。
再生処理は同じAnimationPlayerへ集約され、通常のランタイム更新では物理更新後に1回だけ時間を進めます。

同じモデルに含まれるクリップ同士のブレンドに対応します。モデル本体は共有し、時間と姿勢は個体ごとに保持します。
位置と拡縮は線形補間、回転は最短方向のSLERPで補間した後、親子行列とスキニング用の姿勢を計算します。
