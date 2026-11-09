#pragma once
#include <Windows.h>
#include <cstdint>
#include <memory>
#include <fstream>
#include <string>
#include "DisplaySettings.h"
#include "GameProject.h"
#include "GameTimer.h"

class AudioManager;
class AssetManager;
class DirectXCommon;
class Graphics;
class InputManager;
class PrefabManager;

// ウィンドウ、メッセージループ、DirectX初期化の順序を管理するアプリケーションの土台。
class Engine
{
public:
	Engine();
	~Engine();

	void Initialize(HINSTANCE hInstance, int nCmdShow);
	// ウィンドウ上部に出る題名を変える。Initializeより前に呼べば、その題名でウィンドウを作る。
	// 空文字列なら既定の題名（Editorは"CG2"、ゲームはGameProjectの名前）を使う。
	void SetWindowTitle(const std::wstring& title);
	bool ProcessMessage();
	Graphics* GetGraphics() const { return graphics_.get(); }
	AssetManager* GetAssetManager() const { return assetManager_.get(); }
	PrefabManager* GetPrefabManager() const { return prefabManager_.get(); }
	AudioManager* GetAudioManager() const { return audioManager_.get(); }
	InputManager* GetInputManager() const { return inputManager_.get(); }
	const GameInfo& GetGameInfo() const { return gameInfo_; }
	const DisplaySettings& GetDisplaySettings() const { return display_; }
	// Applies what a script asked for. Only a shipped game changes the window or saves the
	// choice: the editor must not resize itself because a game under test asked to.
	void ApplyDisplayRequest(DisplayRequest& request);
	void SetFullscreen(bool enabled);
	bool IsFullscreen() const { return display_.fullscreen; }
	float GetDeltaTime() const { return gameTimer_.GetDeltaTime(); }
	double GetTotalTime() const { return gameTimer_.GetTotalTime(); }

	static LONG WINAPI ExportDump(EXCEPTION_POINTERS* exception);

private:
	static LRESULT CALLBACK WindowProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam);
	void ApplyPendingResize();
	void LoadGameConfiguration();
	void SaveDisplaySettings();
	// The swap chain is smaller than the window at a low render scale; the OS stretches it.
	uint32_t ScaledSize(uint32_t windowSize) const;

private:
	HWND hWnd_ = nullptr;
	std::wstring windowTitle_;
	static constexpr int32_t kWindowWidth = 1280;
	static constexpr int32_t kWindowHeight = 720;
	uint32_t pendingResizeWidth_ = 0;
	uint32_t pendingResizeHeight_ = 0;
	bool hasPendingResize_ = false;
	uint32_t pendingDpi_ = 0;
	GameInfo gameInfo_;
	DisplaySettings display_;
	RECT windowedRect_{};
	DWORD windowedStyle_ = WS_OVERLAPPEDWINDOW;
	bool windowIsFullscreen_ = false;
	GameTimer gameTimer_;

	// シェーダーコンパイルなどの実行ログを書き出す。
	std::ofstream logStream_;
	std::unique_ptr<DirectXCommon> dxCommon_;
	std::unique_ptr<Graphics> graphics_;
	std::unique_ptr<AssetManager> assetManager_;
	std::unique_ptr<PrefabManager> prefabManager_;
	std::unique_ptr<AudioManager> audioManager_;
	std::unique_ptr<InputManager> inputManager_;
};
