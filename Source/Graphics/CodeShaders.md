# C++とHLSLからマテリアルを作る

`EngineAPI.h`から`MaterialShaderBuilder`と`CG2_MATERIAL_SHADER`を利用できます。
JSONを作成せず、プロジェクトでコンパイルされるC++ファイルへ定義を書いて登録できます。
通常のShader Graph、JSON定義、コード定義は同じMaterial・Inspector・保存処理を使います。

## まずサンプルを使う

1. エンジンを再ビルドして起動します。
2. モデルを選び、Inspectorのモデルレンダラー → マテリアル → 各スロットの「シェーダー」を開きます。
3. `Code/Pulse`（時間で色が点滅）または`Code/Wind`（風の頂点変形・PBR・切り抜き・影）を選びます。
4. 色や速度、画像をInspectorで変更し、シーン／Prefabを保存します。

登録サンプルは[CodeMaterialExamples.cpp](CodeMaterialExamples.cpp)、HLSLは[Shaders/Code](../../Shaders/Code)です。
サンプルは一覧へ登録するだけで、現在のシーンには自動適用しません。

## 独自シェーダーを登録する

例えば`Source/Scripting/MyMaterial.cpp`を作り、Visual StudioのプロジェクトへC++ソースとして追加します。

```cpp
#include "EngineAPI.h"

namespace {
MaterialShaderDefinition MyPulse() {
    return EngineAPI::MaterialShaderBuilder("My/Pulse")
        .Pixel("Shaders/Code/MyPulse.PS.hlsl")
        .Color("Tint", 0.2f, 0.6f, 1.0f)
        .Float("Speed", 2.0f)
        .Texture("MainTexture")
        .Build();
}
}
CG2_MATERIAL_SHADER(MyPulse)
```

`Shaders/Code/MyPulse.PS.hlsl`:

```hlsl
#include "../ShaderSurface.hlsli"
#include "../ShaderGraphCommon.hlsli"

cbuffer Parameters : register(b3) {
    float4 Tint : packoffset(c0);
    float Speed : packoffset(c1);
}

float4 main(VertexShaderOutput input) : SV_TARGET {
    float4 color = gGraphTextures[0].Sample(gSampler, input.texcoord) * Tint;
    color.rgb *= 0.55 + 0.45 * sin(gGraphTime * Speed);
    return color;
}
```

C++の追加・変更には再ビルドが必要です。HLSLと引用形式の`#include "..."`は500ms間隔で変更検知されます。
コンパイル失敗時は最後に成功したPSOを維持し、修正後に再試行します。
起動時に登録自体が失敗した定義は、修正して再起動するか、下記APIで再登録してください。
ファイル名・行を含むエラーは「シェーダーグラフ」のエラー欄、ログ、`GetLastError()`で確認できます。
ファイルのパスはゲームの作業フォルダー基準です。HLSLもゲームへ一緒に配布してください。

## C++の動作から適用する

既存の`EngineAPI::ScriptBehaviour`の`Start(GameContext& game)`などで利用できます。

```cpp
auto* shaders = game.Shaders();
auto* model = game.Component<ModelRendererComponent>();
if (model && shaders && shaders->GetMaterialPipelineState("My/Pulse")) {
    auto material = std::make_shared<Material>(shaders, "My/Pulse");
    material->SetFloat("Speed", 4.0f);
    material->SetFloat4("Tint", 1.0f, 0.4f, 0.2f, 1.0f);
    model->SetShaderMaterial(0, material); // モデル内のマテリアルスロット番号
}
```

GameObjectごとにMaterialインスタンスを作れば個別に調整できます。
同じインスタンスを複数のオブジェクトへ渡すと、変更した値も共有します。
画像は`material->SetTexture("MainTexture", textureGuid, true)`で指定します。最後の値はsRGBです。
画像を指定しないスロットはモデルの基本画像を使います。
数値・画像の個別設定は既存のシーン／Prefab保存に対応します。再起動時には同じ名前のコード定義が必要です。
実行中の変更は通常のPlay Modeと同様、停止時に編集データへ持ち込みません。

## 定義APIとバッファの約束

| API | 設定 |
| --- | --- |
| `Pixel(path, entry)` / `Vertex(path, entry)` | PS／VS。VS省略時は標準Object3d |
| `Shadow(path)` | 影用PS（`main`、`ps_6_0`）。通常描画と同じVSを使う |
| `Float/Float2/Float3/Float4/Color/Int/Bool` | 数値の初期値。ColorはInspectorで色選択 |
| `Texture(name, guid, srgb, id)` | 画像。宣言順にt7～t14へ割り当て |
| `Blend(BlendMode::Normal)` / `Blend(BlendMode::Add)` | 半透明／加算。後方の描画順、深度書込みなし |
| `Blend(BlendMode::None)` | 不透明（既定値） |
| `TwoSided()` / `Depth(test, write)` | 両面・深度設定 |
| `Deformed()` / `AlphaClip()` | 頂点変形・切り抜きのメタ情報 |

Builderの数値は**1項目につき16バイト**、宣言順に`packoffset(c0)`～`packoffset(c15)`です。
最大16項目・合計256バイト、画像は最大8枚です。FloatはHLSLのfloat、Int／Boolは32bit intで定義します。
HLSLの自然な詰め込み順に任せると不一致が生じるので、上例のようにpackoffsetを指定してください。
より細かく詰める場合は`MaterialShaderDefinition.parameters`へ型とバイトoffsetを直接指定できます。
重複名・ID、重なる領域、16バイト境界をまたぐ値、容量超過、非有限値を登録前に拒否します。

数値・画像のIDは省略時に名前を使います。後から名前を変える予定なら、末尾引数に固定IDを指定します。
例: `.Float("Speed", 5.0f, "movement-speed")`。名前を変更してもIDを保てば個別設定を引き継ぎます。

手動登録は`ShaderManager::RegisterMaterialShader(definition, log)`です。
同じコード定義を明示的に差し替える場合は第3引数へ`true`を渡します。失敗時は変更されません。
`ValidateMaterialShader(definition, error)`はGPUなしで構成を検証します。
コードとJSONの間で同じ登録名を上書きできません。プロジェクト内で一意な名前を付けてください。
APIと登録処理は描画・ゲームと同じメインスレッドから呼びます。

## ライト・影・頂点変形

PBRは`ShaderSurface.hlsli`の`EvaluateSurface(input, color, worldNormal, metallic, roughness, true, kLightingModePBR, ao)`で、既存のライト・環境光・影を再利用できます。
`ShaderGraphCommon.hlsli`は共通の時間・カメラ・画面サイズ（b5）、画像8枚（t7～t14）、UV・ノイズ・法線の補助関数を提供します。
通常のモデル画像はt0、標準マテリアルはb0、変換行列はb1、ライトはb2、独自パラメーターはb3、スキニングはb4です。
Root Signatureと頂点形式は標準モデルと共有します。VS／PSの独自エントリーにも対応します。

独自VSでは[Wind.VS.hlsl](../../Shaders/Code/Wind.VS.hlsl)を参考に、スキニング、UV、worldPosition、法線、接線、objectPositionを出力します。
`Deformed()`または`AlphaClip()`を指定したコード材質には`Shadow()`も必要です。
影用PSで通常描画と同じ画像・UV・透明度による`clip`を実行し、頂点変形は共通VSへ置きます。
半透明材質は現行の影描画から除外されます。変形・切り抜き材質は、現在の静的形状DXR反射からも除外します。
頂点変形は見た目の処理であり、物理コライダーは変形しません。

## Compute・独自バッファ・DXRなど

独自Root Signature、描画先、Compute、DXR、複数パスはマテリアルのABIではなく、既存の**Render Feature API**を利用します。
`EngineAPI.h`から`Rendering::IRenderFeature`と`CG2_RENDER_FEATURE(Type)`を利用できるようにしています。
機能のC++ファイルをコンパイル対象へ追加すると、Graphics.cppやmain.cppの変更なしで登録できます。
[描画拡張APIとサンプル](../Rendering/RenderFeatures.md)、[FullscreenTintFeature](../Rendering/Examples/FullscreenTintFeature.h)を参照してください。
コードのHLSLをノードへ自動変換する機能は含みません。Shader Graphの生成HLSLとコード材質は同じ描画基盤を利用します。

## 検証

```powershell
./Tools/Team/Build.ps1 -Configuration Debug -SkipValidation
./Tools/Team/TestCodeShaders.ps1
./Tools/Team/TestCodeShaders.ps1 -Gpu
```

GPUテストは一時フォルダーへ素材をコピーし、自動登録、時間変化、PBRと変形・切り抜きの影、シーン保存、include再読込、コンパイル失敗からの復帰を確認します。
制作中のResourcesは変更しません。

ノード画面での自作HLSL・共通関数・背景参照は[シェーダーグラフの関数](../Editor/ShaderGraphFunctions.md)を参照してください。


材質の保存・共有とVisual Scriptからの演出は[材質アセット](../Editor/MaterialAssets.md)を参照してください。
