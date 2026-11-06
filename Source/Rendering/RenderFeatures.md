# C++ / HLSLによる描画拡張

## 使う

エディターの「描画機能」から、標準シャドウ・スポットライトのシャドウ・Computeカラー調整・DXR反射を設定します。スポットライトの影は最大4灯、解像度128〜4096。初期状態は標準シャドウとスポットライトの影が有効、ComputeとDXRは無効です。

設定は「設定を保存」でResources/RenderPipeline.jsonへ保存します。保存前に外部変更を検出し、未保存の値を勝手に上書きしません。再読み込みはファイルを検証してから反映します。未知のFeature IDは保持し、そのモジュールのないPCでも設定が失われない形にします。

カメラのInspectorには「描画機能の個別設定」があります。上書きを有効にした項目だけ、そのゲームカメラとサムネイルへ適用します。シーンビューはプロジェクトの設定を使用します。カメラの設定はシーン・Prefabへ保存し、既存のInspectorのUndoへ含めます。初期値のない旧シーンも読み込めます。

「実行順序・時間」ではCPUの記録時間とGPUの処理時間を別々に表示します。GPU時間はフェンス完了後に取得するため、数フレーム遅れて表示されます。計測待ちは0msと偽装せず、その旨を表示します。
「シェーダーの診断」ではコンパイルエラーと世代を表示します。「画像・バッファ」から画像を選ぶとプレビューを生成します。深度画像は確認用に明暗を変換し、配列のレイヤーも選べます。

## C++からFeatureを追加する

独立した.cppにIRenderFeatureの実装を作り、その.cppをVisual Studioのプロジェクトへ追加します。登録には次のマクロを使います。

```cpp
#include "Source/Rendering/Examples/FullscreenTintFeature.h"

CG2_RENDER_FEATURE(Rendering::Examples::FullscreenTintFeature)
```

この例は独自のRoot Signature、頂点・ピクセルシェーダー、PSOを使って、トーンマッピング後・ゲームUI前に色を合成します。登録すると「描画機能」に現れます。初期状態は無効です。サンプルのHLSLはShaders/Features/ExampleTint.VS.hlslとExampleTint.PS.hlslです。

自分の実装ではDescribe()に一意なID・表示名・既定の有効状態・パラメーターの名前と範囲を定義します。IDはProject.MyFeatureのように名前空間を付け、保存後に変更しないでください。Build()でRenderGraphへパスを追加します。

Initialize()はGPUリソースや共通データの準備、Resize()はビューのサイズ変更、Disabled()は無効化時の後始末に使えます。GPUへの描画・Dispatch・Copyの記録はパスのexecuteコールバックで行います。Build()は宣言・準備の段階なので、その時点でGPUコマンドを書き込まないでください。

実行中に登録する場合も、描画を記録していないメインスレッドから呼びます。

```cpp
std::string error;
auto& renderer = graphics.Renderer();
renderer.RegisterFeature(std::make_unique<MyFeature>(), &error);
renderer.SetEnabled("Project.MyFeature", true, error);
renderer.SetParameter("Project.MyFeature", "strength", 0.5, error);
```

C++の追加・変更は再ビルドで反映します。DLLプラグインの実行中差し替えではありません。HLSLと引用符で指定したincludeは500ms間隔で変更を検出します。コンパイルに失敗した場合は直前の正常なコードを保持します。独自のバインド構成がRoot Signatureと合わない場合は、そのFeatureの準備を失敗として表示します。

## 描画順序と依存

```text
Shadows
  → BeforeOpaque
  → Opaque（空・不透明物）
  → AfterOpaque（DXR反射など）
  → Transparent（透明物・シーンのSprite）
  → BeforeToneMapping（Computeカラー調整など）
  → ToneMapping
  → BeforeUI
  → UI（グリッド・ゲームUI・シーントランジション）
  → AfterUI
  → Present
```

標準の分離基準はRendererComponentのRenderOrderです。100未満を前半、100以上を後半に描き、同じ順序の要素は従来の登録順を維持します。半透明マテリアルへ変えた場合はRenderOrderも用途に合わせて指定してください。

各パスは、読む・書くリソースと必要なD3D12_RESOURCE_STATESを宣言します。RenderGraphが実行順序、存在しないハンドル、未生成の読み取り、重複名、矛盾する状態、循環依存を検証します。同じ段階で後から宣言された初回の生成元も解決します。必要ならafterへパス名を指定します。描画段階の契約を逆転させる依存はエラーです。

状態遷移とUAVの同期は共通側が行います。Graphが管理する同じ画像に、コールバック内から宣言と異なる状態遷移を追加しないでください。キューは初期版ではDirectキューに統一し、非同期Computeやマルチキュー間のフェンス依存は扱いません。

従来のBeginEditorViewportDraw / EndEditorViewportDrawも利用できますが、新規の描画はGraphics::RenderSceneViewを使います。main.cppとサムネイルは同じRender Graphを使います。既に従来APIで描き終えた画面には後処理だけを適用するため、影など描画前に必要なFeatureは高水準APIを使ってください。

## GPUリソースとモデルを使う

RenderDeviceには次の共通機能があります。

- shaders: HLSLのコンパイル・依存検出・診断
- pipelines: 独自Root Signature、Graphics / Compute PSOのキャッシュ
- resources: 画像・バッファの確保、ビュー作成、GPU完了後の解放
- capabilities: シェーダーモデル・DXR・タイムスタンプの対応状況

画像はresources.Texture()で名前とRenderTextureDescを指定します。名前はFeature固有にしてください。画面サイズが異なる場合はview.keyも含めると、ビュー間のキャッシュを分けられます。view.Import()でGraphへ登録すると、次のビューへ状態を引き継ぎます。

RenderViewにはcolorId、depthId、targetId、画面サイズ、カメラ行列、最終描画先をバインドするbindTargetがあります。scene.modelsからモデル、World行列、現在の姿勢、読み取り専用のModelRendererComponentを取得できます。モデルには頂点・インデックスバッファ、SubMesh、マテリアルへの参照があります。sceneにはライトとスロット番号のスナップショットもあります。借用したコンポーネントや姿勢のポインターを、そのビューの描画終了後まで保持しないでください。

標準のModel / Primitiveの影描画を使いつつ独自の深度PSOを指定する場合は、ScopedDrawPipelinesでshadowRootとshadowを設定できます。その入口ではb0にWorld×LightViewProjection、b4に既存のスキニングパレットを使います。別のバインド構成を使う場合は、公開したメッシュバッファから独自のDrawを発行します。

画像は既定で512MiBの管理予算、バッファは1確保あたり同じ上限です。必要に応じてSetBudgetで調整します。これはエンジン全体のVRAM使用量を保証する上限ではありません。Graphへ登録したリソースやRetire()したオブジェクトは、GPUのフェンスが完了するまで保持します。画像の差し替えでは古いディスクリプタも遅延解放します。

CPUからのコピー元に使うディスクリプタはCPU専用ヒープへ作り、GPU用ヒープへコピーします。標準マテリアルが読む追加のビューはGPUフレームと描画ビューごとに予約し、先行フレームの参照先を書き換えない構成です。

現在のGraphは1ビュー256パス、リソース用ディスクリプタ4096枠です。標準マテリアルとの橋渡しは1GPUフレーム64枠（先頭は既定ビュー）です。容量超過はエラーとして検出します。物理的な制限をなくすものではなく、機能を追加する入口と管理を共通化する構成です。

## DXRの初期対応

対応GPUでは静的モデルからBLASとTLASを作成し、State Object・Shader Tableを使ってDispatchRaysを実行します。モデルの配置変更はTLASへ反映します。シーンが空になる／Featureを無効にする場合はASを遅延解放し、使わなくなったモデルのキャッシュも回収します。

初期版の反射は静的な不透明モデルの基本色を使用します。モデルのRenderer色を使い、テクスチャ・詳細なPBR・透過テクスチャ・ボーン変形・アニメーション付きモデルの反射は対象外です。反射方向の法線は深度から復元するため、輪郭付近では誤差があります。反射の強度と最大距離を設定できます。

DXR非対応GPUではFeatureを利用不可と表示し、通常の描画を続けます。HLSLのライブラリコンパイルとGPUのDXR対応判定は別です。

## テスト

```powershell
./Tools/Team/Build.ps1 -Configuration Debug -SkipValidation
./Tools/Team/TestRendering.ps1
./Tools/Team/TestRendering.ps1 -Gpu
```

通常のテストはGPUを作らず、Graphの依存、設定の検証、競合防止、カメラ設定の保存、描画範囲の分離、各種HLSLとDXRライブラリのコンパイルを確認します。CIへも追加しています。
GPUテストは非表示のウィンドウと.local/Tests内の素材を使い、スポットライトの影、Compute合成、追加C++ Feature、画像プレビュー、DXR実行／フォールバック、シェーダーの再読み込み、GPU計測、リサイズを確認します。制作中のResourcesは変更しません。
