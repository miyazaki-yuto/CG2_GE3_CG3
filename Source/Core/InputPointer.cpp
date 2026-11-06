#include "InputManager.h"
#include <algorithm>

void InputManager::SetPointerCaptureArea(bool available, const RECT& clientArea) {
    pointerAreaLimited_ = true;
    pointerAreaAvailable_ = available;
    pointerArea_ = clientArea;
    if (!available)
        ReleasePointer();
}
bool InputManager::PointerScreenRect(RECT& area) const {
    if (!hWnd_ || GetForegroundWindow() != hWnd_ || !GetClientRect(hWnd_, &area))
        return false;
    if (pointerAreaLimited_) {
        if (!pointerAreaAvailable_)
            return false;
        area.left = (std::max)(area.left, pointerArea_.left);
        area.top = (std::max)(area.top, pointerArea_.top);
        area.right = (std::min)(area.right, pointerArea_.right);
        area.bottom = (std::min)(area.bottom, pointerArea_.bottom);
    }
    if (area.right <= area.left || area.bottom <= area.top)
        return false;
    POINT origin{};
    if (!ClientToScreen(hWnd_, &origin))
        return false;
    OffsetRect(&area, origin.x, origin.y);
    return true;
}
bool InputManager::IsPointerInGameArea() const {
    RECT area{};
    POINT point{};
    return PointerScreenRect(area) && GetCursorPos(&point) && PtInRect(&area, point);
}
bool InputManager::CapturePointer(const void* owner) {
    if (!owner || (pointerOwner_ && pointerOwner_ != owner))
        return false;
    if (pointerOwner_ == owner)
        return true;
    RECT area{};
    POINT position{};
    if (!PointerScreenRect(area) || !GetCursorPos(&position) || !PtInRect(&area, position))
        return false;
    if (!ClipCursor(&area))
        return false;
    pointerReturnPosition_ = position;
    pointerOwner_ = owner;
    // Balance only our own ShowCursor calls, including hosts that already hid it.
    do {
        ++pointerHideCalls_;
    } while (ShowCursor(FALSE) >= 0 && pointerHideCalls_ < 32);
    SetCursorPos((area.left + area.right) / 2, (area.top + area.bottom) / 2);
    return true;
}
void InputManager::ReleasePointer(const void* owner) {
    if (!pointerOwner_ || (owner && pointerOwner_ != owner))
        return;
    pointerOwner_ = nullptr;
    ClipCursor(nullptr);
    while (pointerHideCalls_ > 0) {
        ShowCursor(TRUE);
        --pointerHideCalls_;
    }
    // Do not move the cursor back across another application after focus was lost.
    if (hWnd_ && GetForegroundWindow() == hWnd_)
        SetCursorPos(pointerReturnPosition_.x, pointerReturnPosition_.y);
}
void InputManager::UpdatePointerCapture() {
    if (!pointerOwner_)
        return;
    RECT area{};
    if (IsKeyTriggered(VK_ESCAPE) || !PointerScreenRect(area) || !ClipCursor(&area)) {
        ReleasePointer();
        return;
    }
    SetCursorPos((area.left + area.right) / 2, (area.top + area.bottom) / 2);
}
