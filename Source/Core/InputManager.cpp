#include "InputManager.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <stdexcept>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")
#pragma comment(lib, "xinput.lib")

namespace {

void ThrowIfFailed(HRESULT result, const char* message) {
    if (FAILED(result)) {
        throw std::runtime_error(message);
    }
}

// Menus work with arrows, Enter and the pad out of the box. The stick is left out because a
// menu shown during play would otherwise also react to movement.
void AddMissingUIActions(InputManager::ActionBindings& actions) {
    using S = InputActionSource;
    if (!actions.contains("UINavigateX")) {
        actions["UINavigateX"] = {{S::Key, VK_RIGHT, 1}, {S::Key, VK_LEFT, -1},
                                  {S::GamepadButton, XINPUT_GAMEPAD_DPAD_RIGHT, 1}, {S::GamepadButton, XINPUT_GAMEPAD_DPAD_LEFT, -1}};
    }
    if (!actions.contains("UINavigateY")) {
        actions["UINavigateY"] = {{S::Key, VK_UP, 1}, {S::Key, VK_DOWN, -1},
                                  {S::GamepadButton, XINPUT_GAMEPAD_DPAD_UP, 1}, {S::GamepadButton, XINPUT_GAMEPAD_DPAD_DOWN, -1}};
    }
    if (!actions.contains("UISubmit")) {
        actions["UISubmit"] = {{S::Key, VK_RETURN, 1}, {S::GamepadButton, XINPUT_GAMEPAD_A, 1}};
    }
}

} // namespace

InputManager::~InputManager() {
    ReleasePointer();
    // Acquireしたデバイスは、COMオブジェクトを解放する前に入力の占有を解除する。
    if (mouseDevice_ != nullptr) {
        mouseDevice_->Unacquire();
    }
    if (keyboardDevice_ != nullptr) {
        keyboardDevice_->Unacquire();
    }
}

void InputManager::Initialize(HWND hWnd) {
    assert(hWnd != nullptr);
    hWnd_ = hWnd;

    // DirectInput本体を作成する。キーボードとマウスはこのオブジェクトから生成する。
    ThrowIfFailed(
        DirectInput8Create(
            GetModuleHandleW(nullptr),
            DIRECTINPUT_VERSION,
            IID_IDirectInput8,
            reinterpret_cast<void**>(directInput_.GetAddressOf()),
            nullptr),
        "Failed to create DirectInput 8.");

    ThrowIfFailed(
        directInput_->CreateDevice(
            GUID_SysKeyboard,
            keyboardDevice_.GetAddressOf(),
            nullptr),
        "Failed to create the DirectInput keyboard device.");
    ThrowIfFailed(
        keyboardDevice_->SetDataFormat(&c_dfDIKeyboard),
        "Failed to set the DirectInput keyboard data format.");
    ThrowIfFailed(
        keyboardDevice_->SetCooperativeLevel(
            hWnd_, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE),
        "Failed to set the DirectInput keyboard cooperative level.");

    ThrowIfFailed(
        directInput_->CreateDevice(
            GUID_SysMouse,
            mouseDevice_.GetAddressOf(),
            nullptr),
        "Failed to create the DirectInput mouse device.");
    ThrowIfFailed(
        mouseDevice_->SetDataFormat(&c_dfDIMouse2),
        "Failed to set the DirectInput mouse data format.");
    ThrowIfFailed(
        mouseDevice_->SetCooperativeLevel(
            hWnd_, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE),
        "Failed to set the DirectInput mouse cooperative level.");

    // Blender風カメラで使いやすいよう、マウスは画面座標ではなく相対移動量を取得する。
    DIPROPDWORD axisMode{};
    axisMode.diph.dwSize = sizeof(DIPROPDWORD);
    axisMode.diph.dwHeaderSize = sizeof(DIPROPHEADER);
    axisMode.diph.dwObj = 0;
    axisMode.diph.dwHow = DIPH_DEVICE;
    axisMode.dwData = DIPROPAXISMODE_REL;
    ThrowIfFailed(
        mouseDevice_->SetProperty(DIPROP_AXISMODE, &axisMode.diph),
        "Failed to set the DirectInput mouse axis mode.");

    keyboardDevice_->Acquire();
    mouseDevice_->Acquire();

    // 起動直後にキーやボタンをTrigger扱いしないよう、現在値を前フレームにも入れる。
    currentKeyboard_.fill(0);
    ReadDeviceState(
        keyboardDevice_.Get(),
        static_cast<DWORD>(currentKeyboard_.size()),
        currentKeyboard_.data());
    previousKeyboard_ = currentKeyboard_;

    currentMouse_ = {};
    ReadDeviceState(
        mouseDevice_.Get(),
        sizeof(DIMOUSESTATE2),
        &currentMouse_);
    previousMouse_ = currentMouse_;

    // 絶対カーソル座標はデバッグ表示用。ボタン・移動量・ホイールはDirectInputから取得する。
    if (GetCursorPos(&currentMousePosition_)) {
        ScreenToClient(hWnd_, &currentMousePosition_);
    }

    isGamepadConnected_ =
        XInputGetState(0, &currentGamepad_) == ERROR_SUCCESS;
    previousGamepad_ = currentGamepad_;
    for (DWORD slot = 1; slot < kMaximumPlayers; ++slot) {
        auto& other = others_[slot - 1];
        other.connected = XInputGetState(slot, &other.current) == ERROR_SUCCESS;
        other.previous = other.current;
    }
    if (std::filesystem::exists("Resources/InputActions.cfg")) {
        LoadActionBindings("Resources/InputActions.cfg", actionError_);
    }
    UpdateActions(true);
}

void InputManager::Update() {
    previousKeyboard_ = currentKeyboard_;
    currentKeyboard_.fill(0);
    ReadDeviceState(
        keyboardDevice_.Get(),
        static_cast<DWORD>(currentKeyboard_.size()),
        currentKeyboard_.data());

    previousMouse_ = currentMouse_;
    currentMouse_ = {};
    ReadDeviceState(
        mouseDevice_.Get(),
        sizeof(DIMOUSESTATE2),
        &currentMouse_);

    if (GetCursorPos(&currentMousePosition_)) {
        ScreenToClient(hWnd_, &currentMousePosition_);
    }

    // ゲームパッドはDirectInputよりXInputの方が振動やトリガーを扱いやすいため継続する。
    previousGamepad_ = currentGamepad_;
    currentGamepad_ = {};
    isGamepadConnected_ =
        XInputGetState(0, &currentGamepad_) == ERROR_SUCCESS;
    PollOtherPads();
    UpdateActions();
    UpdatePointerCapture();
}

bool InputManager::ReadDeviceState(
    IDirectInputDevice8* device,
    DWORD dataSize,
    void* destination) {
    assert(device != nullptr);
    assert(destination != nullptr);

    HRESULT result = device->GetDeviceState(dataSize, destination);
    if (SUCCEEDED(result)) {
        return true;
    }

    // Alt+Tabなどでフォーカスを失うとAcquireが解除される。
    // フォーカスが戻ったフレームで再取得し、利用者側に再初期化を要求しない。
    result = device->Acquire();
    while (result == DIERR_INPUTLOST) {
        result = device->Acquire();
    }
    if (FAILED(result)) {
        return false;
    }

    return SUCCEEDED(device->GetDeviceState(dataSize, destination));
}

bool InputManager::IsKeyPressed(int virtualKey) const {
    return IsVirtualKeyDown(currentKeyboard_, virtualKey);
}

bool InputManager::IsKeyTriggered(int virtualKey) const {
    return IsVirtualKeyDown(currentKeyboard_, virtualKey) &&
        !IsVirtualKeyDown(previousKeyboard_, virtualKey);
}

bool InputManager::IsKeyReleased(int virtualKey) const {
    return !IsVirtualKeyDown(currentKeyboard_, virtualKey) &&
        IsVirtualKeyDown(previousKeyboard_, virtualKey);
}

bool InputManager::IsMousePressed(MouseButton button) const {
    const size_t index = MouseButtonToIndex(button);
    return IsDirectInputStateDown(currentMouse_.rgbButtons[index]);
}

bool InputManager::IsMouseTriggered(MouseButton button) const {
    const size_t index = MouseButtonToIndex(button);
    return IsDirectInputStateDown(currentMouse_.rgbButtons[index]) &&
        !IsDirectInputStateDown(previousMouse_.rgbButtons[index]);
}

bool InputManager::IsMouseReleased(MouseButton button) const {
    const size_t index = MouseButtonToIndex(button);
    return !IsDirectInputStateDown(currentMouse_.rgbButtons[index]) &&
        IsDirectInputStateDown(previousMouse_.rgbButtons[index]);
}

POINT InputManager::GetMouseDelta() const {
    return { currentMouse_.lX, currentMouse_.lY };
}

const XINPUT_STATE* InputManager::PadState(int player, bool previous) const {
    if (player == 0) {
        return !isGamepadConnected_ ? nullptr : previous ? &previousGamepad_ : &currentGamepad_;
    }
    if (player < 0 || player >= kMaximumPlayers) {
        return nullptr;
    }
    const auto& other = others_[static_cast<size_t>(player) - 1];
    return !other.connected ? nullptr : previous ? &other.previous : &other.current;
}

bool InputManager::IsGamepadConnected(int player) const {
    return PadState(player) != nullptr;
}

bool InputManager::IsGamepadButtonPressed(WORD button, int player) const {
    const auto* pad = PadState(player);
    return pad != nullptr && (pad->Gamepad.wButtons & button) != 0;
}

bool InputManager::IsGamepadButtonTriggered(WORD button, int player) const {
    const auto* pad = PadState(player);
    return pad != nullptr && (pad->Gamepad.wButtons & button) != 0 &&
        (PadState(player, true)->Gamepad.wButtons & button) == 0;
}

bool InputManager::IsGamepadButtonReleased(WORD button, int player) const {
    const auto* pad = PadState(player);
    return pad != nullptr && (pad->Gamepad.wButtons & button) == 0 &&
        (PadState(player, true)->Gamepad.wButtons & button) != 0;
}

GamepadStick InputManager::GetLeftStick(int player) const {
    const auto* pad = PadState(player);
    if (pad == nullptr) {
        return {};
    }
    return {
        NormalizeThumbStick(pad->Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE),
        NormalizeThumbStick(pad->Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE)
    };
}

GamepadStick InputManager::GetRightStick(int player) const {
    const auto* pad = PadState(player);
    if (pad == nullptr) {
        return {};
    }
    return {
        NormalizeThumbStick(pad->Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE),
        NormalizeThumbStick(pad->Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE)
    };
}

float InputManager::GetLeftTrigger(int player) const {
    const auto* pad = PadState(player);
    return pad != nullptr ? NormalizeTrigger(pad->Gamepad.bLeftTrigger) : 0.0f;
}

float InputManager::GetRightTrigger(int player) const {
    const auto* pad = PadState(player);
    return pad != nullptr ? NormalizeTrigger(pad->Gamepad.bRightTrigger) : 0.0f;
}

bool InputManager::IsDirectInputStateDown(BYTE state) {
    return (state & 0x80u) != 0;
}

bool InputManager::IsVirtualKeyDown(
    const std::array<BYTE, 256>& keyboardState,
    int virtualKey) {
    // VK_SHIFTなど左右共通の仮想キーは、DirectInputでは左右別なので両方を確認する。
    if (virtualKey == VK_SHIFT) {
        return IsDirectInputStateDown(keyboardState[DIK_LSHIFT]) ||
            IsDirectInputStateDown(keyboardState[DIK_RSHIFT]);
    }
    if (virtualKey == VK_CONTROL) {
        return IsDirectInputStateDown(keyboardState[DIK_LCONTROL]) ||
            IsDirectInputStateDown(keyboardState[DIK_RCONTROL]);
    }
    if (virtualKey == VK_MENU) {
        return IsDirectInputStateDown(keyboardState[DIK_LMENU]) ||
            IsDirectInputStateDown(keyboardState[DIK_RMENU]);
    }

    const int directInputKey = VirtualKeyToDirectInputKey(virtualKey);
    return directInputKey >= 0 && directInputKey < 256 &&
        IsDirectInputStateDown(
            keyboardState[static_cast<size_t>(directInputKey)]);
}

int InputManager::VirtualKeyToDirectInputKey(int virtualKey) {
    if (virtualKey < 0 || virtualKey > 0xff) {
        return -1;
    }

    // VKコードをハードコードせず、現在のキーボードレイアウトに対応するスキャンコードへ変換する。
    const UINT scanCode = MapVirtualKeyW(
        static_cast<UINT>(virtualKey), MAPVK_VK_TO_VSC_EX);
    if (scanCode == 0) {
        return -1;
    }

    int directInputKey = static_cast<int>(scanCode & 0xffu);
    // E0拡張キーはDirectInputのDIK値で上位ビットが立つ。
    if ((scanCode & 0xff00u) == 0xe000u) {
        directInputKey |= 0x80;
    }
    return directInputKey;
}

size_t InputManager::MouseButtonToIndex(MouseButton button) {
    const size_t index = static_cast<size_t>(button);
    assert(index < 5);
    return index < 5 ? index : 0;
}

float InputManager::NormalizeThumbStick(SHORT value, SHORT deadZone) {
    const int magnitude = std::abs(static_cast<int>(value));
    if (magnitude <= deadZone) {
        return 0.0f;
    }

    const float normalized = (std::min)(1.0f, static_cast<float>(magnitude - deadZone) /
        static_cast<float>(32767 - deadZone));
    return value < 0
        ? -(std::min)(normalized, 1.0f)
        : (std::min)(normalized, 1.0f);
}

float InputManager::NormalizeTrigger(BYTE value) {
    if (value <= XINPUT_GAMEPAD_TRIGGER_THRESHOLD) {
        return 0.0f;
    }
    return static_cast<float>(
        value - XINPUT_GAMEPAD_TRIGGER_THRESHOLD) /
        static_cast<float>(255 - XINPUT_GAMEPAD_TRIGGER_THRESHOLD);
}

InputManager::InputManager() { ResetActionBindings(); }

void InputManager::ResetActionBindings() {
    using S = ActionSource;
    actions_ = {
        {"MoveX", {{S::Key, 'D', 1}, {S::Key, 'A', -1}, {S::LeftStickX, 0, 1}}},
        {"MoveY", {{S::Key, 'W', 1}, {S::Key, 'S', -1}, {S::LeftStickY, 0, 1}}},
        {"Jump", {{S::Key, VK_SPACE, 1}, {S::GamepadButton, XINPUT_GAMEPAD_A, 1}}},
        {"Sprint",{{S::Key,VK_SHIFT,1},{S::GamepadButton,XINPUT_GAMEPAD_LEFT_THUMB,1}}},
        {"Dash",{{S::Key,'Q',1},{S::GamepadButton,XINPUT_GAMEPAD_B,1}}},
        {"Fire", {{S::MouseButton, 0, 1}, {S::RightTrigger, 0, 1}}}
    };
    AddMissingUIActions(actions_);
    UpdateActions(true);
}

bool InputManager::SetActionBindings(const ActionBindings& bindings, std::string& error) {
    if (bindings.size() > 128) { error = "入力アクションは128件以内にしてください。"; return false; }
    for (const auto& [name, items] : bindings) {
        if (name.empty() || name.size() > 128 || name.find_first_of("\r\n\t") != std::string::npos || name.find('\0') != std::string::npos || items.size() > 32) {
            error = "アクション名または割り当て数が不正です。"; return false;
        }
        for (const auto& item : items) {
            const int source = static_cast<int>(item.source);
            if (source < 0 || source > static_cast<int>(ActionSource::MouseWheel) || !std::isfinite(item.scale) || std::abs(item.scale) > 100.0f ||
                (item.source == ActionSource::Key && (item.code < 0 || item.code > 255)) ||
                (item.source == ActionSource::MouseButton && (item.code < 0 || item.code > 4)) ||
                (item.source == ActionSource::GamepadButton && (item.code <= 0 || (item.code & ~0xF3FF) != 0))) {
                error = "入力割り当てが不正です。"; return false;
            }
        }
    }
    actions_ = bindings;
    UpdateActions(true);
    error.clear(); return true;
}

bool InputManager::SaveActionBindings(const std::string& path, std::string& error) const {
    const std::filesystem::path file = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
    std::error_code ec;
    if (file.has_parent_path()) { std::filesystem::create_directories(file.parent_path(), ec); }
    if (ec) { error = "入力設定の保存先を作成できません。"; return false; }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << "CG2InputActions 1\n" << actions_.size() << '\n' << std::setprecision(9);
    for (const auto& [name, bindings] : actions_) {
        out << std::quoted(name) << ' ' << bindings.size() << '\n';
        for (const auto& item : bindings) { out << static_cast<int>(item.source) << ' ' << item.code << ' ' << item.scale << '\n'; }
    }
    if (!out.good()) { error = "入力設定を保存できません。"; return false; }
    error.clear(); return true;
}

bool InputManager::LoadActionBindings(const std::string& path, std::string& error) {
    std::ifstream in(std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size())), std::ios::binary);
    std::string magic; int version = 0; size_t count = 0;
    if (!(in >> magic >> version >> count) || magic != "CG2InputActions" || version != 1 || count > 128) { error = "入力設定の形式が不正です。"; return false; }
    ActionBindings loaded;
    for (size_t i = 0; i < count; ++i) {
        std::string name; size_t size = 0;
        if (!(in >> std::quoted(name) >> size) || loaded.contains(name) || size > 32) { error = "入力設定のアクションが不正です。"; return false; }
        auto& items = loaded[name];
        for (size_t j = 0; j < size; ++j) {
            int source = 0; ActionBinding item;
            if (!(in >> source >> item.code >> item.scale)) { error = "入力設定の割り当てが不正です。"; return false; }
            item.source = static_cast<ActionSource>(source); items.push_back(item);
        }
    }
    in >> std::ws;
    if (!in.eof()) { error = "入力設定の末尾に不正なデータがあります。"; return false; }
    if(!loaded.contains("Sprint"))loaded["Sprint"]={{ActionSource::Key,VK_SHIFT,1},{ActionSource::GamepadButton,XINPUT_GAMEPAD_LEFT_THUMB,1}};
    if(!loaded.contains("Dash"))loaded["Dash"]={{ActionSource::Key,'Q',1},{ActionSource::GamepadButton,XINPUT_GAMEPAD_B,1}};
    AddMissingUIActions(loaded);
    return SetActionBindings(loaded, error);
}

float InputManager::ReadActionBinding(const ActionBinding& item, bool previous, int player) const {
    const auto* padState = PadState(player, previous);
    switch (item.source) {
    case ActionSource::GamepadButton: return padState && (padState->Gamepad.wButtons & item.code) ? 1.f : 0.f;
    case ActionSource::LeftStickX: return padState ? NormalizeThumbStick(padState->Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) : 0.f;
    case ActionSource::LeftStickY: return padState ? NormalizeThumbStick(padState->Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE) : 0.f;
    case ActionSource::RightStickX: return padState ? NormalizeThumbStick(padState->Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE) : 0.f;
    case ActionSource::RightStickY: return padState ? NormalizeThumbStick(padState->Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE) : 0.f;
    case ActionSource::LeftTrigger: return padState ? NormalizeTrigger(padState->Gamepad.bLeftTrigger) : 0.f;
    case ActionSource::RightTrigger: return padState ? NormalizeTrigger(padState->Gamepad.bRightTrigger) : 0.f;
    default: break;
    }
    // The keyboard and mouse belong to the first player.
    if (player != 0) {
        return 0.f;
    }
    const auto& keys = previous ? previousKeyboard_ : currentKeyboard_;
    const auto& mouse = previous ? previousMouse_ : currentMouse_;
    switch (item.source) {
    case ActionSource::Key: return IsVirtualKeyDown(keys, item.code) ? 1.f : 0.f;
    case ActionSource::MouseButton:
        return item.code >= 0 && item.code < 5 && IsDirectInputStateDown(mouse.rgbButtons[item.code]) ? 1.f : 0.f;
    case ActionSource::MouseDeltaX: return static_cast<float>(mouse.lX);
    case ActionSource::MouseDeltaY: return static_cast<float>(mouse.lY);
    case ActionSource::MouseWheel: return static_cast<float>(mouse.lZ) / WHEEL_DELTA;
    default: break;
    }
    return 0.f;
}
std::pair<float, float> InputManager::EvaluateBindings(const std::vector<ActionBinding>& bindings, int player) const {
    float current = 0, previous = 0;
    for (const auto& binding : bindings) {
        current += ReadActionBinding(binding, false, player) * binding.scale;
        previous += ReadActionBinding(binding, true, player) * binding.scale;
    }
    return {std::clamp(current, -1.f, 1.f), std::clamp(previous, -1.f, 1.f)};
}

void InputManager::UpdateActions(bool initialize) {
    const auto update = [&](std::map<std::string, ActionState>& states, int player) {
        if (initialize) { states.clear(); }
        for (const auto& [name, bindings] : actions_) {
            auto& state = states[name];
            state.previous = state.current;
            float value = 0.0f;
            for (const auto& item : bindings) { value += ReadActionBinding(item, false, player) * item.scale; }
            state.current = std::clamp(value, -1.0f, 1.0f);
            if (initialize) { state.previous = state.current; }
        }
    };
    update(actionStates_, 0);
    for (int player = 1; player < kMaximumPlayers; ++player) {
        auto& other = others_[static_cast<size_t>(player) - 1];
        // Stay empty until a pad appears, so most games never pay for extra players.
        if (other.connected || !other.actions.empty()) {
            update(other.actions, player);
        }
    }
}
const std::map<std::string, InputManager::ActionState>* InputManager::ActionStates(int player) const {
    if (player == 0) { return &actionStates_; }
    return player > 0 && player < kMaximumPlayers ? &others_[static_cast<size_t>(player) - 1].actions : nullptr;
}
float InputManager::GetActionValue(const std::string& name, int player) const {
    const auto* states = ActionStates(player);
    if (states == nullptr) { return 0.0f; }
    const auto it = states->find(name); return it != states->end() ? it->second.current : 0.0f;
}
bool InputManager::IsActionPressed(const std::string& name, int player) const { return std::abs(GetActionValue(name, player)) > 0.5f; }
bool InputManager::IsActionTriggered(const std::string& name, int player) const {
    const auto* states = ActionStates(player);
    if (states == nullptr) { return false; }
    const auto it = states->find(name);
    return it != states->end() && std::abs(it->second.current) > 0.5f && std::abs(it->second.previous) <= 0.5f;
}
bool InputManager::IsActionReleased(const std::string& name, int player) const {
    const auto* states = ActionStates(player);
    if (states == nullptr) { return false; }
    const auto it = states->find(name);
    return it != states->end() && std::abs(it->second.current) <= 0.5f && std::abs(it->second.previous) > 0.5f;
}

#ifdef _DEBUG
void InputManager::SetPadForTest(int player, const XINPUT_STATE& state, bool connected) {
    if (player == 0) {
        previousGamepad_ = currentGamepad_;
        currentGamepad_ = state;
        isGamepadConnected_ = connected;
    } else {
        auto& other = others_.at(static_cast<size_t>(player) - 1);
        other.previous = other.current;
        other.current = state;
        other.connected = connected;
    }
    UpdateActions();
}
#endif

void InputManager::PollOtherPads() {
    const bool pollEmptySlots = ++padPollFrame_ % 60 == 0;
    for (DWORD slot = 1; slot < kMaximumPlayers; ++slot) {
        auto& other = others_[slot - 1];
        other.previous = other.current;
        if (other.connected || pollEmptySlots) {
            XINPUT_STATE state{};
            other.connected = XInputGetState(slot, &state) == ERROR_SUCCESS;
            other.current = other.connected ? state : XINPUT_STATE{};
        }
    }
}

InputManager::FrameState InputManager::CaptureFrameState() const {
    FrameState state;
    state.keyboard = currentKeyboard_; state.previousKeyboard = previousKeyboard_;
    state.mouse = currentMouse_; state.previousMouse = previousMouse_;
    state.mousePosition = currentMousePosition_; state.gamepad = currentGamepad_;
    state.previousGamepad = previousGamepad_; state.connected = isGamepadConnected_;
    for (const auto& [name, action] : actionStates_) { state.actions[name] = {action.current, action.previous}; }
    for (size_t i = 0; i < others_.size(); ++i) {
        auto& saved = state.others[i];
        saved.gamepad = others_[i].current; saved.previousGamepad = others_[i].previous; saved.connected = others_[i].connected;
        for (const auto& [name, action] : others_[i].actions) { saved.actions[name] = {action.current, action.previous}; }
    }
    return state;
}
void InputManager::RestoreFrameState(const FrameState& state) {
    currentKeyboard_ = state.keyboard; previousKeyboard_ = state.previousKeyboard;
    currentMouse_ = state.mouse; previousMouse_ = state.previousMouse;
    currentMousePosition_ = state.mousePosition; currentGamepad_ = state.gamepad;
    previousGamepad_ = state.previousGamepad; isGamepadConnected_ = state.connected;
    actionStates_.clear();
    for (const auto& [name, action] : state.actions) { actionStates_[name] = {action.first, action.second}; }
    for (size_t i = 0; i < others_.size(); ++i) {
        const auto& saved = state.others[i];
        others_[i].current = saved.gamepad; others_[i].previous = saved.previousGamepad; others_[i].connected = saved.connected;
        others_[i].actions.clear();
        for (const auto& [name, action] : saved.actions) { others_[i].actions[name] = {action.first, action.second}; }
    }
}
