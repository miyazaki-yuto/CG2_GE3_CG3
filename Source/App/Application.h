#pragma once

#include <Windows.h>

#include <string>
#include <utility>

// プロセス全体の起動と終了を担当するクラス。
// コマンドラインツールの実行、COMの初期化、Gameの実行、終了時の検証結果出力を順に行う。
class Application {
public:
    // ウィンドウ上部に出る題名。Runより前に呼ぶ。呼ばなければ既定の題名を使う。
    void SetWindowTitle(std::wstring title) { windowTitle_ = std::move(title); }

    // WinMainから呼ばれ、プロセスの終了コードを返す。
    int Run(HINSTANCE hInstance, int nCmdShow);

private:
    std::wstring windowTitle_;
};
