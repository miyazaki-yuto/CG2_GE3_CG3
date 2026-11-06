# 画面全体の演出

アセットブラウザーの「シェーダーグラフ」で`.shadergraph.json`を開き、かんたん設定で調整できます。

- CRT：ブラウン管の湾曲・走査線・RGBマスク・ノイズ
- LensDistortion：樽型／糸巻き型のレンズ歪み
- ChromaticAberration：RGBの色ずれ
- Vignette：周辺減光・被弾時の着色
- FilmGrain：モノクロ／カラーのフィルム粒子
- Pixelate：ピクセル化・モザイク
- HeatHaze：陽炎・水中の揺れ
- RadialBlur：放射状のぼかし

ライティングの「描画機能」で対象をONにして使用します。同梱アセットは初期状態ではOFFです。グラフを編集したら「保存して適用」で更新します。

「効果の強さ」は0で元の画面、1で演出を完全に反映します。ゲームUIやImGuiにはかかりません。

詳細は[画面効果アセットの使い方](../../../../Source/Editor/ScreenEffects.md)を参照してください。グラフと`.meta`、`.post.json`、`.generated.CS.hlsl`を一緒に共有します。
