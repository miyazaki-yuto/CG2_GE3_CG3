#pragma once

#include "InputBinding.h"
#include <utility>
#include <Windows.h>
#ifndef DIRECTINPUT_VERSION
#define DIRECTINPUT_VERSION 0x0800
#endif
#include <dinput.h>
#include <wrl.h>
#include <Xinput.h>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

// マウスボタンを、Win32の仮想キー番号を意識せず指定するための列挙型。
enum class MouseButton : uint8_t {
    Left,
    Right,
    Middle,
    X1,
    X2,
};

struct GamepadStick {
    float x;
    float y;
};

// DirectInputキーボード・マウスと、XInputゲームパッドの状態を管理する。
// Pressed=押している間、Triggered=押した瞬間、Released=離した瞬間。
class InputManager {
public:
    using ActionSource = InputActionSource;
    using ActionBinding = InputActionBinding;
    // Current/previous values from one retained simulation frame, without changing project actions.
    std::pair<float, float> EvaluateBindings(const std::vector<ActionBinding>& bindings) const;
    using ActionBindings = std::map<std::string, std::vector<ActionBinding>>;
    InputManager();
    const ActionBindings& GetActionBindings() const { return actions_; }
    bool SetActionBindings(const ActionBindings& bindings, std::string& error);
    void ResetActionBindings();
    bool SaveActionBindings(const std::string& path, std::string& error) const;
    bool LoadActionBindings(const std::string& path, std::string& error);
    bool HasAction(const std::string& name) const { return actions_.contains(name); }
    float GetActionValue(const std::string& name) const;
    bool IsActionPressed(const std::string& name) const;
    bool IsActionTriggered(const std::string& name) const;
    bool IsActionReleased(const std::string& name) const;
    const std::string& GetActionError() const { return actionError_; }
    ~InputManager();

    InputManager(const InputManager&) = delete;
    InputManager& operator=(const InputManager&) = delete;

    // Retain one simulation frame's input while its call stack is suspended.
    struct FrameState {
        std::array<BYTE, 256> keyboard{}, previousKeyboard{};
        DIMOUSESTATE2 mouse{}, previousMouse{};
        POINT mousePosition{};
        XINPUT_STATE gamepad{}, previousGamepad{};
        bool connected = false;
        std::map<std::string, std::pair<float, float>> actions;
    };
    FrameState CaptureFrameState() const;
    void RestoreFrameState(const FrameState& state);
    void Initialize(HWND hWnd);

    // Engine::ProcessMessageから1フレームに1回呼ぶ。
    void Update();

    // Runtime pointer capture is owned by one live controller, never serialized.
    bool CapturePointer(const void* owner);
    void ReleasePointer(const void* owner = nullptr);
    bool IsPointerCapturedBy(const void* owner) const { return pointerOwner_ == owner && owner; }
    bool IsPointerInGameArea() const;
    void SetPointerCaptureArea(bool available, const RECT& clientArea = {});

    bool IsKeyPressed(int virtualKey) const;
    bool IsKeyTriggered(int virtualKey) const;
    bool IsKeyReleased(int virtualKey) const;

    bool IsMousePressed(MouseButton button) const;
    bool IsMouseTriggered(MouseButton button) const;
    bool IsMouseReleased(MouseButton button) const;
    POINT GetMousePosition() const { return currentMousePosition_; }
    POINT GetMouseDelta() const;
    int GetMouseWheelDelta() const {
        return static_cast<int>(currentMouse_.lZ);
    }

    bool IsGamepadConnected() const { return isGamepadConnected_; }
    bool IsGamepadButtonPressed(WORD button) const;
    bool IsGamepadButtonTriggered(WORD button) const;
    bool IsGamepadButtonReleased(WORD button) const;
    GamepadStick GetLeftStick() const;
    GamepadStick GetRightStick() const;
    float GetLeftTrigger() const;
    float GetRightTrigger() const;

private:
    bool PointerScreenRect(RECT& area) const;
    void UpdatePointerCapture();
    const void* pointerOwner_ = nullptr;
    RECT pointerArea_{};
    POINT pointerReturnPosition_{};
    int pointerHideCalls_ = 0;
    bool pointerAreaLimited_ = false, pointerAreaAvailable_ = false;
#ifdef _DEBUG
    friend struct InputManagerTestAccess;
#endif
    struct ActionState { float current = 0.0f; float previous = 0.0f; };
    void UpdateActions(bool initialize = false);
    float ReadActionBinding(const ActionBinding& binding, bool previous = false) const;
    ActionBindings actions_;
    std::map<std::string, ActionState> actionStates_;
    std::string actionError_;
    bool ReadDeviceState(
        IDirectInputDevice8* device,
        DWORD dataSize,
        void* destination);
    static bool IsDirectInputStateDown(BYTE state);
    static bool IsVirtualKeyDown(
        const std::array<BYTE, 256>& keyboardState,
        int virtualKey);
    static int VirtualKeyToDirectInputKey(int virtualKey);
    static size_t MouseButtonToIndex(MouseButton button);
    static float NormalizeThumbStick(SHORT value, SHORT deadZone);
    static float NormalizeTrigger(BYTE value);
    HWND hWnd_ = nullptr;

    // DirectInput本体と、システムキーボード／マウスを表すデバイス。
    Microsoft::WRL::ComPtr<IDirectInput8> directInput_;
    Microsoft::WRL::ComPtr<IDirectInputDevice8> keyboardDevice_;
    Microsoft::WRL::ComPtr<IDirectInputDevice8> mouseDevice_;
    std::array<BYTE, 256> currentKeyboard_{};
    std::array<BYTE, 256> previousKeyboard_{};

    DIMOUSESTATE2 currentMouse_{};
    DIMOUSESTATE2 previousMouse_{};
    POINT currentMousePosition_{};

    XINPUT_STATE currentGamepad_{};
    XINPUT_STATE previousGamepad_{};
    bool isGamepadConnected_ = false;
};
