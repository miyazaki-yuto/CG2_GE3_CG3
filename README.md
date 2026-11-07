# CG2 Engine

DirectX 12 で動く Windows 向けの 2D・3D ゲームエンジンです。初心者と上級者が同じプロジェクトを一緒に編集して、ゲームを作れることを目指しています。

## はじめかた

### C++ を変更しない人（企画・デザイン・ノード担当）

1. [Git](https://git-scm.com/) と [Git LFS](https://git-lfs.com/) を入れて、リポジトリを取得します。

   ```powershell
   winget install Git.Git
   winget install GitHub.GitLFS
   git lfs install
   git clone <リポジトリのURL>
   ```

2. プログラム担当から受け取ったエディターのフォルダーを `Artifacts` に置きます。
3. `Start.cmd` をダブルクリックします。

### C++ を変更する人

Visual Studio 2026（C++ によるデスクトップ開発）が必要です。

```powershell
./Tools/Team/Setup.ps1
./Tools/Team/Build.ps1 -Configuration Development -Package
```

不足しているツールは `Setup.ps1` がインストール方法と一緒に知らせます。`-Package` で作られた `Artifacts/Editor-...` フォルダーを、他のメンバーに渡せます。

## ビルド構成

| 構成 | 用途 |
| --- | --- |
| Debug | C++ のデバッグ。起動時にセルフテストを実行します |
| Development | 普段の制作。エディターを含みます |
| Release | ゲーム本体。エディターを含みません。配布は `Tools/Team/BuildGame.ps1` で書き出します |

## 資料

| 知りたいこと | 資料 |
| --- | --- |
| チームでの作業手順、キー設定、検証 | [Tools/Team/README.md](Tools/Team/README.md) |
| できること、できないことの一覧 | [IMPLEMENTED_FEATURES.md](IMPLEMENTED_FEATURES.md) |
| サンプルからゲームを作り始める | [Resources/Starters/README.md](Resources/Starters/README.md) |
| 初心者と上級者の共同制作 | [Source/Editor/Coauthoring.md](Source/Editor/Coauthoring.md) |
| Visual Script | [Source/Scripting/VisualScriptExperience.md](Source/Scripting/VisualScriptExperience.md) |
| ゲーム UI | [Source/Editor/UIEditor.md](Source/Editor/UIEditor.md) |
| シェーダーグラフ | [Source/Editor/ShaderGraphEditor.md](Source/Editor/ShaderGraphEditor.md) |
| C++ のゲーム API | [Source/Scripting/EngineAPI.md](Source/Scripting/EngineAPI.md) |
| 描画の拡張 | [Source/Rendering/RenderFeatures.md](Source/Rendering/RenderFeatures.md) |

## コミットする前に

素材は本体と `.meta` を一緒にコミットします。`.meta` がない素材は、次のコマンドでまとめて登録できます。GUID が別々にならないよう、1 人が実行してコミットしてください。

```powershell
Start-Process ./Build/bin/x64/Development/CG2.exe -ArgumentList '--register-missing-meta .' -Wait
```
