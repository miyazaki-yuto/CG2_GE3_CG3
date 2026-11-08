#include "InputManager.h"

#include "VisualScriptJson.h"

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
    // A pad left running after the game closes keeps shaking.
    StopVibration();
    AdvanceVibration(0);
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
    lastVibrationTick_ = std::chrono::steady_clock::now();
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
    UpdateRebind();
    UpdateActions();
    UpdatePointerCapture();
    const auto now = std::chrono::steady_clock::now();
    AdvanceVibration(std::chrono::duration<float>(now - lastVibrationTick_).count());
    lastVibrationTick_ = now;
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
    baseActions_ = actions_;
    RebuildActions();
}

void InputManager::RebuildActions() {
    actions_ = baseActions_;
    for (const auto& [name, bindings] : userActions_) {
        // An action the project has since removed is simply not used.
        if (const auto found = actions_.find(name); found != actions_.end()) { found->second = bindings; }
    }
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
    baseActions_ = bindings;
    RebuildActions();
    error.clear(); return true;
}

bool InputManager::SaveActionBindings(const std::string& path, std::string& error) const {
    const std::filesystem::path file = std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(path.data()), path.size()));
    std::error_code ec;
    if (file.has_parent_path()) { std::filesystem::create_directories(file.parent_path(), ec); }
    if (ec) { error = "入力設定の保存先を作成できません。"; return false; }
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    out << "CG2InputActions 1\n" << baseActions_.size() << '\n' << std::setprecision(9);
    for (const auto& [name, bindings] : baseActions_) {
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
    if (states == nullptr || ActionsSuppressed()) { return 0.0f; }
    const auto it = states->find(name); return it != states->end() ? it->second.current : 0.0f;
}
bool InputManager::IsActionPressed(const std::string& name, int player) const { return std::abs(GetActionValue(name, player)) > 0.5f; }
bool InputManager::IsActionTriggered(const std::string& name, int player) const {
    const auto* states = ActionStates(player);
    if (states == nullptr || ActionsSuppressed()) { return false; }
    const auto it = states->find(name);
    return it != states->end() && std::abs(it->second.current) > 0.5f && std::abs(it->second.previous) <= 0.5f;
}
bool InputManager::IsActionReleased(const std::string& name, int player) const {
    const auto* states = ActionStates(player);
    if (states == nullptr || ActionsSuppressed()) { return false; }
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
    UpdateRebind();
    UpdateActions();
}
void InputManager::SetKeyForTest(int virtualKey, bool down) {
    previousKeyboard_ = currentKeyboard_;
    const int key = VirtualKeyToDirectInputKey(virtualKey);
    if (key >= 0 && key < 256) { currentKeyboard_[static_cast<size_t>(key)] = down ? 0x80 : 0; }
    UpdateRebind();
    UpdateActions();
}
#endif

namespace {
InputManager::RebindDevice DeviceOf(InputActionSource source) {
    using S = InputActionSource;
    return source == S::Key || source == S::MouseButton || source == S::MouseDeltaX || source == S::MouseDeltaY ||
                   source == S::MouseWheel
               ? InputManager::RebindDevice::KeyboardMouse
               : InputManager::RebindDevice::Gamepad;
}
}

bool InputManager::BeginRebind(const std::string& name, int slot, RebindDevice device) {
    if (!actions_.contains(name) || slot < 0 || slot > 32) { return false; }
    rebindAction_ = name;
    rebindSlot_ = slot;
    rebindDevice_ = device;
    rebindConflict_.clear();
    rebindFinished_ = false;
    rebindState_ = RebindState::Listening;
    return true;
}

void InputManager::CancelRebind() {
    if (rebindState_ != RebindState::Listening) { return; }
    rebindState_ = RebindState::Cancelled;
    rebindFinished_ = true;
    rebindHeld_ = false;
}

bool InputManager::ConsumeRebindFinished() {
    return std::exchange(rebindFinished_, false);
}

bool InputManager::FinishRebind(const ActionBinding& pressed) {
    auto bindings = actions_.at(rebindAction_);
    int seen = 0;
    bool replaced = false;
    ActionBinding assigned = pressed;
    for (auto& binding : bindings) {
        if (DeviceOf(binding.source) != rebindDevice_) { continue; }
        if (seen++ == rebindSlot_) {
            // "Move left" stays negative whatever key is chosen for it. A stick pushed the negative
            // way flips the sign, so pushing it still produces what the action expects.
            assigned.scale = binding.scale * (pressed.scale < 0 ? -1.0f : 1.0f);
            binding = assigned;
            replaced = true;
            break;
        }
    }
    if (!replaced) { bindings.push_back(assigned); }
    rebindConflict_.clear();
    for (const auto& [name, others] : actions_) {
        if (name == rebindAction_) { continue; }
        for (const auto& other : others) {
            if (other.source == assigned.source && other.code == assigned.code) { rebindConflict_ = name; }
        }
    }
    userActions_[rebindAction_] = std::move(bindings);
    rebindPressed_ = assigned;
    rebindHeld_ = true; // Otherwise the press that was just assigned would also act as a game input.
    rebindState_ = RebindState::Done;
    rebindFinished_ = true;
    RebuildActions();
    return SaveUserBindings();
}

void InputManager::UpdateRebind() {
    if (rebindHeld_ && std::abs(ReadActionBinding(rebindPressed_)) <= 0.5f) {
        bool anyPad = false;
        for (int player = 0; player < kMaximumPlayers; ++player) {
            anyPad = anyPad || std::abs(ReadActionBinding(rebindPressed_, false, player)) > 0.5f;
        }
        if (!anyPad) { rebindHeld_ = false; }
    }
    if (rebindState_ != RebindState::Listening) { return; }
    if (IsKeyTriggered(VK_ESCAPE)) {
        CancelRebind();
        return;
    }
    using S = InputActionSource;
    if (rebindDevice_ == RebindDevice::KeyboardMouse) {
        for (int key = 8; key < 256; ++key) {
            // The left and right forms of Shift and the like are covered by the general key.
            if (key == VK_ESCAPE || (key >= VK_LSHIFT && key <= VK_RMENU)) { continue; }
            if (IsKeyTriggered(key)) {
                FinishRebind({S::Key, key, 1});
                return;
            }
        }
        for (int button = 0; button < 5; ++button) {
            if (IsMouseTriggered(static_cast<MouseButton>(button))) {
                FinishRebind({S::MouseButton, button, 1});
                return;
            }
        }
        return;
    }
    for (int player = 0; player < kMaximumPlayers; ++player) {
        const auto* now = PadState(player);
        const auto* before = PadState(player, true);
        if (now == nullptr || before == nullptr) { continue; }
        const WORD pressed = now->Gamepad.wButtons & static_cast<WORD>(~before->Gamepad.wButtons);
        for (int bit = 0; bit < 16; ++bit) {
            if ((pressed & (1 << bit)) != 0) {
                FinishRebind({S::GamepadButton, 1 << bit, 1});
                return;
            }
        }
        const std::pair<S, std::pair<float, float>> analog[] = {
            {S::LeftTrigger, {NormalizeTrigger(now->Gamepad.bLeftTrigger), NormalizeTrigger(before->Gamepad.bLeftTrigger)}},
            {S::RightTrigger, {NormalizeTrigger(now->Gamepad.bRightTrigger), NormalizeTrigger(before->Gamepad.bRightTrigger)}},
            {S::LeftStickX, {NormalizeThumbStick(now->Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE), NormalizeThumbStick(before->Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE)}},
            {S::LeftStickY, {NormalizeThumbStick(now->Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE), NormalizeThumbStick(before->Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE)}},
            {S::RightStickX, {NormalizeThumbStick(now->Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE), NormalizeThumbStick(before->Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE)}},
            {S::RightStickY, {NormalizeThumbStick(now->Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE), NormalizeThumbStick(before->Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE)}},
        };
        for (const auto& [source, values] : analog) {
            if (std::abs(values.first) > 0.5f && std::abs(values.second) <= 0.5f) {
                FinishRebind({source, 0, values.first < 0 ? -1.0f : 1.0f});
                return;
            }
        }
    }
}

bool InputManager::LoadUserBindings(const std::filesystem::path& file) {
    userBindingsFile_ = file;
    userActions_.clear();
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        RebuildActions();
        return true;
    }
    using namespace VisualScriptJson;
    std::ifstream in(file, std::ios::binary);
    std::ostringstream buffer;
    buffer << in.rdbuf();
    JsonValue root;
    std::string error;
    ActionBindings loaded;
    bool valid = JsonParser(buffer.str()).Parse(root, error);
    const auto* actions = valid ? root.Find("actions") : nullptr;
    valid = actions != nullptr && actions->type == JsonValue::Type::Object && actions->object.size() <= 128;
    if (valid) {
        for (const auto& [name, list] : actions->object) {
            if (list.type != JsonValue::Type::Array || list.array.size() > 32) { valid = false; break; }
            auto& target = loaded[name];
            for (const auto& item : list.array) {
                const auto* source = item.Find("source");
                const auto* code = item.Find("code");
                const auto* scale = item.Find("scale");
                if (!source || !code || !scale || source->number < 0 ||
                    source->number > static_cast<int>(ActionSource::MouseWheel) || !std::isfinite(scale->number) ||
                    std::abs(scale->number) > 100) {
                    valid = false;
                    break;
                }
                target.push_back({static_cast<ActionSource>(static_cast<int>(source->number)), static_cast<int>(code->number), static_cast<float>(scale->number)});
            }
        }
    }
    if (!valid) {
        actionError_ = "キー設定のファイルが壊れているので、初期設定を使います。";
        RebuildActions();
        return false;
    }
    userActions_ = std::move(loaded);
    RebuildActions();
    return true;
}

void InputManager::ClearUserBindings() {
    CancelRebind();
    rebindState_ = RebindState::Idle;
    rebindHeld_ = false;
    userBindingsFile_.clear();
    userActions_.clear();
    RebuildActions();
}

void InputManager::ResetUserBindings(const std::string& name) {
    if (name.empty()) {
        userActions_.clear();
    } else {
        userActions_.erase(name);
    }
    RebuildActions();
    SaveUserBindings();
}

bool InputManager::SaveUserBindings() {
    if (userBindingsFile_.empty()) { return true; }
    using namespace VisualScriptJson;
    auto actions = Object();
    for (const auto& [name, bindings] : userActions_) {
        auto list = Array();
        for (const auto& binding : bindings) {
            auto item = Object();
            item.object = {{"source", Number(static_cast<int>(binding.source))}, {"code", Number(binding.code)}, {"scale", Number(binding.scale)}};
            list.array.push_back(std::move(item));
        }
        actions.object[name] = std::move(list);
    }
    auto root = Object();
    root.object = {{"version", Number(1)}, {"actions", std::move(actions)}};
    std::error_code ec;
    if (userBindingsFile_.has_parent_path()) { std::filesystem::create_directories(userBindingsFile_.parent_path(), ec); }
    auto temp = userBindingsFile_;
    temp += L".tmp";
    {
        std::ofstream out(temp, std::ios::binary | std::ios::trunc);
        out << Dump(root, true) << '\n';
        out.flush();
        if (!out.good()) {
            actionError_ = "キー設定を保存できません。";
            return false;
        }
    }
    std::filesystem::rename(temp, userBindingsFile_, ec);
    if (ec) {
        actionError_ = "キー設定を保存できません。";
        std::filesystem::remove(temp, ec);
        return false;
    }
    return true;
}

std::string InputManager::DescribeBinding(const ActionBinding& binding) {
    using S = ActionSource;
    switch (binding.source) {
    case S::Key: {
        LONG packed = static_cast<LONG>(MapVirtualKeyW(static_cast<UINT>(binding.code), MAPVK_VK_TO_VSC)) << 16;
        // Arrows and the like share scan codes with the number pad unless marked as extended.
        const int code = binding.code;
        if ((code >= VK_PRIOR && code <= VK_DOWN) || code == VK_INSERT || code == VK_DELETE) { packed |= 1L << 24; }
        wchar_t name[64]{};
        const int length = GetKeyNameTextW(packed, name, static_cast<int>(std::size(name)));
        if (length <= 0) { return "?"; }
        const int bytes = WideCharToMultiByte(CP_UTF8, 0, name, length, nullptr, 0, nullptr, nullptr);
        std::string text(static_cast<size_t>(bytes), '\0');
        WideCharToMultiByte(CP_UTF8, 0, name, length, text.data(), bytes, nullptr, nullptr);
        return text;
    }
    case S::MouseButton: {
        static const char* names[] = {"左クリック", "右クリック", "中クリック", "マウス4", "マウス5"};
        return binding.code >= 0 && binding.code < 5 ? names[binding.code] : "?";
    }
    case S::GamepadButton:
        switch (binding.code) {
        case XINPUT_GAMEPAD_A: return "A";
        case XINPUT_GAMEPAD_B: return "B";
        case XINPUT_GAMEPAD_X: return "X";
        case XINPUT_GAMEPAD_Y: return "Y";
        case XINPUT_GAMEPAD_LEFT_SHOULDER: return "LB";
        case XINPUT_GAMEPAD_RIGHT_SHOULDER: return "RB";
        case XINPUT_GAMEPAD_START: return "Start";
        case XINPUT_GAMEPAD_BACK: return "Back";
        case XINPUT_GAMEPAD_LEFT_THUMB: return "L3";
        case XINPUT_GAMEPAD_RIGHT_THUMB: return "R3";
        case XINPUT_GAMEPAD_DPAD_UP: return "十字キー上";
        case XINPUT_GAMEPAD_DPAD_DOWN: return "十字キー下";
        case XINPUT_GAMEPAD_DPAD_LEFT: return "十字キー左";
        case XINPUT_GAMEPAD_DPAD_RIGHT: return "十字キー右";
        default: return "?";
        }
    case S::LeftStickX: return "左スティック横";
    case S::LeftStickY: return "左スティック縦";
    case S::RightStickX: return "右スティック横";
    case S::RightStickY: return "右スティック縦";
    case S::LeftTrigger: return "LT";
    case S::RightTrigger: return "RT";
    case S::MouseDeltaX: return "マウス横";
    case S::MouseDeltaY: return "マウス縦";
    case S::MouseWheel: return "ホイール";
    }
    return "?";
}

std::string InputManager::DescribeAction(const std::string& name, RebindDevice device, int slot) const {
    const auto found = actions_.find(name);
    if (found == actions_.end()) { return {}; }
    int seen = 0;
    for (const auto& binding : found->second) {
        if (DeviceOf(binding.source) == device && seen++ == slot) { return DescribeBinding(binding); }
    }
    return {};
}

void InputManager::SetVibration(int player, float low, float high, float seconds) {
    if (player < 0 || player >= kMaximumPlayers || !std::isfinite(low) || !std::isfinite(high) || !std::isfinite(seconds) || seconds <= 0) { return; }
    auto& state = vibrations_[static_cast<size_t>(player)];
    low = std::clamp(low, 0.0f, 1.0f);
    high = std::clamp(high, 0.0f, 1.0f);
    if (state.lowSeconds <= 0 || low >= state.low) {
        state.low = low;
        state.lowSeconds = seconds;
    }
    if (state.highSeconds <= 0 || high >= state.high) {
        state.high = high;
        state.highSeconds = seconds;
    }
}

void InputManager::StopVibration(int player) {
    for (int index = 0; index < kMaximumPlayers; ++index) {
        if (player >= 0 && player != index) { continue; }
        auto& state = vibrations_[static_cast<size_t>(index)];
        state.low = state.high = state.lowSeconds = state.highSeconds = 0;
    }
}

void InputManager::SetVibrationStrength(float strength) {
    vibrationStrength_ = std::isfinite(strength) ? std::clamp(strength, 0.0f, 1.0f) : 1.0f;
}

std::pair<float, float> InputManager::GetVibration(int player) const {
    if (player < 0 || player >= kMaximumPlayers) { return {0.0f, 0.0f}; }
    const auto& state = vibrations_[static_cast<size_t>(player)];
    return {state.sentLow, state.sentHigh};
}

void InputManager::AdvanceVibration(float seconds) {
    const bool background = hWnd_ != nullptr && GetForegroundWindow() != hWnd_;
    for (int player = 0; player < kMaximumPlayers; ++player) {
        auto& state = vibrations_[static_cast<size_t>(player)];
        state.lowSeconds = (std::max)(0.0f, state.lowSeconds - seconds);
        state.highSeconds = (std::max)(0.0f, state.highSeconds - seconds);
        if (state.lowSeconds <= 0) { state.low = 0; }
        if (state.highSeconds <= 0) { state.high = 0; }
        const bool silent = background || vibrationSuspended_;
        const float low = silent ? 0.0f : state.low * vibrationStrength_;
        const float high = silent ? 0.0f : state.high * vibrationStrength_;
        if (low == state.sentLow && high == state.sentHigh) { continue; }
        state.sentLow = low;
        state.sentHigh = high;
        if (hWnd_ != nullptr && PadState(player) != nullptr) {
            XINPUT_VIBRATION vibration{};
            vibration.wLeftMotorSpeed = static_cast<WORD>(low * 65535.0f);
            vibration.wRightMotorSpeed = static_cast<WORD>(high * 65535.0f);
            XInputSetState(static_cast<DWORD>(player), &vibration);
        }
    }
}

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
