#include "Application.h"

#include "CommandLineTools.h"
#include "Engine.h"
#include "Game.h"
#include "GamePackage.h"
#include "ShaderManager.h"

#include <filesystem>
#include <fstream>
#include <string>

#ifdef _DEBUG
#include <dxgi1_6.h>
#include <dxgidebug.h>
#include <wrl.h>
#pragma comment(lib, "dxguid.lib")
#endif

int Application::Run(HINSTANCE hInstance, int nCmdShow) {
    if (const auto toolExitCode = CommandLineTools::RunTool()) {
        return *toolExitCode;
    }

    const LaunchOptions options = CommandLineTools::ParseLaunchOptions();
    if (options.smokeFrames > 0)
        nCmdShow = SW_HIDE;
    ShaderManager::SetCacheRecording(options.buildShaderCache);
#ifndef USE_IMGUI
    {
        std::string runtimeError;
        if (!GamePackage::PrepareRuntime(runtimeError)) {
            if (options.smokeFrames == 0)
                MessageBoxA(nullptr, runtimeError.c_str(), "Game data error", MB_OK | MB_ICONERROR);
            return -1;
        }
    }
#endif
    // クラッシュダンプの登録
    SetUnhandledExceptionFilter(Engine::ExportDump);

    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr)) {
        return -1;
    }

    // エンジンの起動とゲームループ。GameはCOMの解放より前に破棄する。
    std::string sceneFailures;
    {
        Game game;
        game.SetWindowTitle(windowTitle_);
        if (!game.Initialize(hInstance, nCmdShow, options)) {
            return -1;
        }
        game.Run();
        game.Finalize();
        sceneFailures = game.GetSceneFailures();
    }

#ifdef _DEBUG
    Microsoft::WRL::ComPtr<IDXGIDebug1> dxgiDebug;
    if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(&dxgiDebug)))) {
        // 生き残っているオブジェクトを詳細に出力ウィンドウに表示する
        dxgiDebug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_ALL);
    }
#endif

    CoUninitialize();
    if (options.checkScenes) {
        // Written even when empty, so a stale report from an earlier run cannot be mistaken for this one.
        std::error_code directoryError;
        std::filesystem::create_directories(".local/Validation", directoryError);
        std::ofstream(".local/Validation/SceneCheck.txt", std::ios::binary) << sceneFailures;
        if (!sceneFailures.empty())
            return 3;
    }
    return 0;
}
