# CG2 Engine

DirectX 12 で動く Windows 向けの 2D・3D ゲームエンジンです。初心者と上級者が同じプロジェクトを一緒に編集して、ゲームを作れることを目指しています。

## はじめかた

全員が Visual Studio 2026 からエディターを起動します。

1. 次のものを入れます。
   - Visual Studio 2026（C++ によるデスクトップ開発）
   - [Git](https://git-scm.com/) と [Git LFS](https://git-lfs.com/)

   ```powershell
   winget install --source winget Git.Git
   winget install --source winget GitHub.GitLFS
   ```

2. リポジトリを取得して、準備を実行します。外部ライブラリのビルドに時間がかかります。

   ```powershell
   git clone <リポジトリのURL>
   cd <取得したフォルダー>
   ./Tools/Team/Setup.ps1
   ```

3. `CG2.slnx` を開き、上の構成を **Development** にして `F5` を押します。

`git pull` のあとも `F5` を押すだけで、変わった部分がビルドされます。エンジンに影響する変更は [CHANGELOG.md](CHANGELOG.md) に書いてあります。

不具合を見つけたら、GitHub の Issue に「エンジンの不具合」のテンプレートで報告してください。エンジンのコードを直すのは担当者 1 人です。

### Visual Studio を入れずに試す

`Artifacts` にエディターのフォルダーを置くと、`Start.cmd` で起動できます。

## ビルド構成

| 構成 | 用途 |
| --- | --- |
| Development | **普段の制作。** エディターを含みます |
| Debug | エンジンの不具合調査。起動時にセルフテストを実行するので、起動に時間がかかります |
| Release | ゲーム本体。エディターを含みません。配布は `Tools/Team/BuildGame.ps1` で書き出します |

## 資料

| 知りたいこと | 資料 |
| --- | --- |
| チームでの作業手順、キー設定、検証 | [Tools/Team/README.md](Tools/Team/README.md) |
| エンジンの変更履歴 | [CHANGELOG.md](CHANGELOG.md) |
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
