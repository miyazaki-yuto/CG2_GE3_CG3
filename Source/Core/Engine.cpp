#include "Engine.h"
#include "AssetManager.h"
#include "AudioManager.h"
#include "DirectXCommon.h"
#include "Graphics.h"
#include "InputManager.h"
#include "PrefabManager.h"
#include <filesystem>
#include <chrono>
#include <format>

// クラッシュダンプはDebug/Releaseの両方で利用するため、ImGuiとは独立して読み込む。
#include <DbgHelp.h>
#include <strsafe.h>
#include <dwmapi.h>
#pragma comment(lib, "Dbghelp.lib")
#pragma comment(lib, "dwmapi.lib")

#ifdef _DEBUG
#include <dxgidebug.h>
#pragma comment(lib, "dxguid.lib")
#endif

#ifdef USE_IMGUI
#include "externals/imgui/imgui.h"
#include "externals/imgui/imgui_impl_win32.h"
#include "EditorTheme.h"
// ImGuiのメッセージハンドラーの宣言
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
#endif

Engine::Engine() = default;

LRESULT CALLBACK Engine::WindowProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
	// CreateWindowの最後の引数で渡したEngineを、ウィンドウへ関連付ける。
	Engine* engine = reinterpret_cast<Engine*>(
		GetWindowLongPtr(hWnd, GWLP_USERDATA));
	if (message == WM_NCCREATE) {
		const CREATESTRUCT* createStruct =
			reinterpret_cast<const CREATESTRUCT*>(lParam);
		engine = static_cast<Engine*>(createStruct->lpCreateParams);
		SetWindowLongPtr(
			hWnd,
			GWLP_USERDATA,
			reinterpret_cast<LONG_PTR>(engine));
	}

#ifdef USE_IMGUI
	// メッセージは最初にImGuiに渡す
	if (ImGui_ImplWin32_WndProcHandler(hWnd, message, wParam, lParam)) {
		return true;
	}
#endif

	switch (message)
	{
	case WM_SIZE:
		if (engine != nullptr && wParam != SIZE_MINIMIZED) {
			const uint32_t width = static_cast<uint32_t>(LOWORD(lParam));
			const uint32_t height = static_cast<uint32_t>(HIWORD(lParam));
			if (width > 0 && height > 0) {
				// ドラッグ中はWM_SIZEが何度も届くため、値だけ保存してメッセージ処理後に1回反映する。
				engine->pendingResizeWidth_ = width;
				engine->pendingResizeHeight_ = height;
				engine->hasPendingResize_ = true;
			}
		}
		return 0;
	case WM_DPICHANGED:
		if (engine != nullptr) {
			// The style changes at the next frame boundary, like resizing. The move below
			// sends WM_SIZE, which resizes the swap chain the same way.
			engine->pendingDpi_ = HIWORD(wParam);
			const RECT* suggested = reinterpret_cast<const RECT*>(lParam);
			SetWindowPos(hWnd, nullptr, suggested->left, suggested->top,
				suggested->right - suggested->left, suggested->bottom - suggested->top,
				SWP_NOZORDER | SWP_NOACTIVATE);
		}
		return 0;
	case WM_DESTROY:
		PostQuitMessage(0);
		return 0;
	}
	return DefWindowProc(hWnd, message, wParam, lParam);
}

Engine::~Engine()
{
	inputManager_.reset();

	// SourceVoiceを先に止めてから、描画関連とDirectX 12を破棄する。
	audioManager_.reset();

	prefabManager_.reset();

	// AssetManagerのshared_ptr<Model>はGraphicsのDirectXリソースを参照する。
	// Graphicsより先にキャッシュを破棄して、寿命の逆転を防ぐ。
	assetManager_.reset();

	// 依存する順に破棄する Graphics → DirectXCommon。
	if (graphics_) {
		// Graphics のリソース解放前に、GPU処理の完全な完了を待つ
		graphics_.reset();
	}

	// Graphicsが使い終わってから、DirectXの土台となるリソースを解放する。
	if (dxCommon_) {
		dxCommon_.reset();
	}

	// DXGIのライブオブジェクト確認はデバッグ用SDKに依存するため、Debugビルドだけで行う。
#ifdef _DEBUG
	Microsoft::WRL::ComPtr<IDXGIDebug1> debug;
	if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(debug.GetAddressOf())))) {
		debug->ReportLiveObjects(DXGI_DEBUG_ALL, DXGI_DEBUG_RLO_ALL);
		debug->ReportLiveObjects(DXGI_DEBUG_APP, DXGI_DEBUG_RLO_ALL);
		debug->ReportLiveObjects(DXGI_DEBUG_D3D12, DXGI_DEBUG_RLO_ALL);
	}
#endif
}
void Engine::Initialize(HINSTANCE hInstance, int nCmdShow)
{
	OutputDebugStringA("Hello, DirectX\n");

	// ログ設定: シェーダーコンパイルなどの記録を実行ごとのファイルに残す。
	std::filesystem::create_directories("logs");
	auto now = std::chrono::system_clock::now();
	auto nowSeconds = std::chrono::time_point_cast<std::chrono::seconds>(now);
	std::chrono::zoned_time localTime{ std::chrono::current_zone(), nowSeconds };
	std::string dateString = std::format("{:%Y%m%d_%H%M%S}", localTime);
	logStream_.open(std::format("logs/{}.log", dateString));

	// ウィンドウクラスの登録: OSがメッセージをWindowProcへ送るための設定
	WNDCLASS wc{};
	wc.lpfnWndProc = WindowProc;
	wc.lpszClassName = L"CG2WindowClass";
	wc.hInstance = hInstance;
	wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
	RegisterClass(&wc);

	RECT wrc = { 0, 0, kWindowWidth, kWindowHeight };
	AdjustWindowRect(&wrc, WS_OVERLAPPEDWINDOW, FALSE);

	hWnd_ = CreateWindow(
		wc.lpszClassName, L"CG2", WS_OVERLAPPEDWINDOW,
		CW_USEDEFAULT, CW_USEDEFAULT,
		wrc.right - wrc.left, wrc.bottom - wrc.top,
		nullptr, nullptr, hInstance, this);

	// Match the native title bar and border to the near-black editor theme.
	// Unsupported DWM attributes are ignored on older Windows versions.
	if (hWnd_ != nullptr) {
		const BOOL useDarkMode = TRUE;
		DwmSetWindowAttribute(hWnd_, DWMWA_USE_IMMERSIVE_DARK_MODE,
			&useDarkMode, sizeof(useDarkMode));
		const COLORREF captionColor = RGB(19, 20, 23);
		const COLORREF textColor = RGB(230, 232, 235);
		const COLORREF borderColor = RGB(40, 42, 46);
		DwmSetWindowAttribute(hWnd_, DWMWA_CAPTION_COLOR,
			&captionColor, sizeof(captionColor));
		DwmSetWindowAttribute(hWnd_, DWMWA_TEXT_COLOR,
			&textColor, sizeof(textColor));
		DwmSetWindowAttribute(hWnd_, DWMWA_BORDER_COLOR,
			&borderColor, sizeof(borderColor));
	}

	// キーボードとマウスは作成したウィンドウに対して初期化する
	inputManager_ = std::make_unique<InputManager>();
	inputManager_->Initialize(hWnd_);

	ShowWindow(hWnd_, nCmdShow);

	// DirectXCommonを先に作り、Graphicsが必要とするDevice/CommandListを用意する
	dxCommon_ = std::make_unique<DirectXCommon>();
	dxCommon_->Initialize(hWnd_, kWindowWidth, kWindowHeight);

	// GraphicsはDirectXCommonを借りて、PSO・テクスチャ・描画クラスを初期化する
	graphics_ = std::make_unique<Graphics>();
	graphics_->Initialize(
		dxCommon_.get(), hWnd_, kWindowWidth, kWindowHeight, logStream_);

	// モデル・テクスチャは以降、ファイルパスではなくAssetManagerのGUIDで参照する
	assetManager_ = std::make_unique<AssetManager>();
	if (!assetManager_->Initialize(graphics_.get(), "Resources")) {
		OutputDebugStringA((assetManager_->GetLastError() + "\n").c_str());
	}
	prefabManager_ = std::make_unique<PrefabManager>();
	prefabManager_->Initialize(
		assetManager_.get(), graphics_.get(), inputManager_.get());

	// XAudio2はDirectX 12とは独立したシステムだが、Engineが寿命をまとめて管理する
	audioManager_ = std::make_unique<AudioManager>();
	if (!audioManager_->Initialize()) {
		OutputDebugStringA((audioManager_->GetLastError() + "\n").c_str());
		audioManager_.reset();
	}

#ifdef USE_IMGUI
	// The editor's UI grows with the monitor scale, so its window should too.
	if (const UINT dpi = GetDpiForWindow(hWnd_); dpi > USER_DEFAULT_SCREEN_DPI) {
		RECT area{};
		SystemParametersInfo(SPI_GETWORKAREA, 0, &area, 0);
		RECT scaled = { 0, 0, MulDiv(kWindowWidth, dpi, USER_DEFAULT_SCREEN_DPI), MulDiv(kWindowHeight, dpi, USER_DEFAULT_SCREEN_DPI) };
		AdjustWindowRectExForDpi(&scaled, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);
		SetWindowPos(hWnd_, nullptr, 0, 0,
			(std::min)(scaled.right - scaled.left, area.right - area.left),
			(std::min)(scaled.bottom - scaled.top, area.bottom - area.top),
			SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
	}
#endif

	// 初期化時間を最初のDeltaTimeへ含めないよう、全システムの準備完了後に計測を開始する
	gameTimer_.Reset();
}

bool Engine::ProcessMessage()
{
	// Wait before reading messages and input so this frame uses the newest input.
	if (dxCommon_ != nullptr) {
		dxCommon_->WaitForPresentReady();
	}
	MSG msg{};
	// メッセージがある限り処理する。メッセージがない場合はすぐ戻り、ゲーム更新・描画を続ける
	while (PeekMessage(&msg, NULL, 0, 0, PM_REMOVE))
	{
		// ウィンドウの×ボタンなどが押され、終了メッセージが来たら false を返す
		if (msg.message == WM_QUIT)
		{
			return false;
		}
		TranslateMessage(&msg);
		DispatchMessage(&msg);
	}
	ApplyPendingResize();
#ifdef USE_IMGUI
	if (pendingDpi_ != 0) {
		EditorTheme::ApplyDpiScale(static_cast<float>(pendingDpi_) / 96.0f);
		pendingDpi_ = 0;
	}
#endif
	if (inputManager_ != nullptr) {
		inputManager_->Update();
	}
	// メッセージ処理を含め、前フレームから実際に経過した時間を確定する
	gameTimer_.Tick();
	// 終了メッセージが来ていなければ true を返すゲーム続行
	return true;
}

void Engine::ApplyPendingResize()
{
	if (!hasPendingResize_ || dxCommon_ == nullptr || graphics_ == nullptr) {
		return;
	}

	// SwapChainと深度バッファを先に作り直し、その後で投影行列の画面比率を更新する
	dxCommon_->Resize(pendingResizeWidth_, pendingResizeHeight_);
	graphics_->Resize(pendingResizeWidth_, pendingResizeHeight_);
	hasPendingResize_ = false;
}

LONG WINAPI Engine::ExportDump(EXCEPTION_POINTERS* exception)
{
	// 予期しない例外時に.dmpを作成し、後からVisual Studioで原因を追跡できるようにする
	SYSTEMTIME time;
	GetLocalTime(&time);
	wchar_t filePath[MAX_PATH] = { 0 };
	CreateDirectory(L"./Dumps", nullptr);
	StringCchPrintfW(filePath, MAX_PATH, L"./Dumps/CrashDump_%04d%02d%02d_%02d%02d%02d.dmp",
		time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond);

	HANDLE dumoFileHandle = CreateFile(filePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_WRITE | FILE_SHARE_READ, 0, CREATE_ALWAYS, 0, 0);

	DWORD processId = GetCurrentProcessId();
	DWORD threadId = GetCurrentThreadId();

	MINIDUMP_EXCEPTION_INFORMATION minidumpInformation{ 0 };
	minidumpInformation.ThreadId = threadId;
	minidumpInformation.ExceptionPointers = exception;
	minidumpInformation.ClientPointers = TRUE;

	MiniDumpWriteDump(GetCurrentProcess(), processId, dumoFileHandle, MiniDumpNormal, &minidumpInformation, nullptr, nullptr);
	// ダンプファイルのハンドルを閉じてリソースを解放
	if (dumoFileHandle && dumoFileHandle != INVALID_HANDLE_VALUE) {
		CloseHandle(dumoFileHandle);
	}
	return EXCEPTION_EXECUTE_HANDLER;
}
