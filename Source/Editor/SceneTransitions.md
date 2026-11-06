# ゲーム構成のシーントランジション

## 設定する

1. 「ゲーム構成」で、シーンカード直下の「＋ トランジションを追加」を押す。
2. フェード／左からワイプ／右からワイプを選ぶ。
3. 色、覆う時間、覆ったままの時間、開く時間、滑らかな変化を設定する。
4. 「プレビュー」で確認し、「適用」する。
5. 「すべて保存」でゲーム構成ファイルへ保存する。

黒への暗転は既定の色。白へのフェードは色を白にする。
キャンセルでは構成を変更しない。適用・削除はそれぞれ構成のUndo／Redoで戻せる。
設定したカードのボタンを再度押すと編集でき、「削除」で演出を外せる。
プレビューは既存のサムネイルを使い、シーンの切り替えやゲームのStart／Updateを実行しない。

## ゲーム中に適用する

既存のVisual Scriptの「次のシーンへ」「指定したシーンへ」「現在のシーンを再開始」を使う。
C++のSceneNavigator.Next／GoTo／Restartからも同じ設定が使われる。
追加しただけでシーンが自動的に進むことはない。
エディターでカードをクリックする編集用のシーン切り替えは、従来どおり即座に行う。

設定は「このシーンから移動するときの演出」として、出発元のGUIDへ紐付ける。
並べ替えても同じシーンに残り、次へ・指定先へ・再開始のいずれにも適用する。
最後のカードにも設定でき、再開始や指定先への移動で使える。
構成からシーンを外すと、その設定も外れる。Undoでは一緒に復元する。

## 実行順序

```text
遷移要求
  → 現在の画面を覆う
  → 完全に覆ったフレームの表示を確認
  → 指定時間だけ保持
  → 安全なフレーム境界でシーンを読み替える
  → 覆っている間に新しいシーンのStartを実行
  → Startで生成したオブジェクトも初期化
  → 新しい画面を開く
  → 通常のUpdate・物理・入力を再開
```

演出中のUIクリックと通常のゲーム更新を止め、二重のシーン遷移要求を防ぐ。
Startが次の遷移を予約した場合は、現在の演出を終えてから次の要求を処理する。
読み込みに失敗した場合は元のシーンを維持し、覆いを解除してGameSession.lastErrorへ理由を残す。
再生停止では演出と待機中の移動先を破棄する。

演出の時計はゲームのポーズ／デバッグ用の固定時間刻みから独立する。
ポーズ状態自体はシーンを切り替えても維持する。ポーズ中の移動ではStartは再開後に実行する。
新しいシーンのStartがブレークポイントで止まった場合は、デバッガーの再開を待ってから開く。

描画はトーンマッピングとゲームUIの後に行い、画面の余白も含めて覆う。
UIのないシーンでも表示する。ImGuiのないReleaseにも同じ描画処理を使う。

## 保存とAPI

GameProject.jsonはversion 2へ保存する。version 1は演出なしとして読み込める。
シーンJSON、Prefab、シーンの並び順そのものは変更しない。
再生開始時に構成を複製し、実行中の並び順と演出設定を固定する。

```cpp
SceneTransitionSettings settings;
settings.kind = SceneTransitionSettings::Kind::Fade;
settings.outSeconds = 0.25f;
settings.holdSeconds = 0;
settings.inSeconds = 0.25f;
settings.color = {0, 0, 0};
settings.smooth = true;
project.SetTransition(sourceSceneGuid, settings, error);
project.Save(error);
```

独自の実行ループでは、フレーム先頭のGraphics::BeginDraw後に
PlayModeManager::ApplyPendingSceneChange(message, realDeltaSeconds)を呼ぶ。
Sceneを描画し、Graphics::EndDrawで表示した後にNotifyFramePresented()を呼ぶ。
この表示確認により、低FPSや0秒の設定でも読み替え前の画面が露出することを防ぐ。
