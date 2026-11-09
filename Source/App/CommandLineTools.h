#pragma once

#include <optional>

// 起動オプションのうち、ゲームを起動したまま動作を変えるもの。
struct LaunchOptions {
    // 0より大きいと、ウィンドウを隠してこのフレーム数だけ動かしてから終了する。
    int smokeFrames = 0;
    bool buildShaderCache = false;
    bool checkScenes = false;
    bool releaseUnused = false;
};

// コマンドライン引数を読み取るクラス。
// ウィンドウを作らずに終わるツール機能と、ゲーム起動時のオプション解析を担当する。
class CommandLineTools {
public:
    // --register-missing-meta などのツール機能を実行した場合は、その終了コードを返す。
    // ツール指定がなければ空を返し、通常どおりゲームを起動する。
    static std::optional<int> RunTool();

    // --smoke-test [frames]: 非表示で起動し、指定フレーム後に正常終了する。失敗はダイアログでなく
    // 終了コードになるため、ビルドマシンから使える。
    // --build-shader-cache: 全Sceneを読み込み、コンパイル済みシェーダーをShaders/Cacheへ書き出す。
    // --check-scenes: 全Sceneを読み込み、失敗したSceneがあれば終了コードを3にする。
    static LaunchOptions ParseLaunchOptions();
};
