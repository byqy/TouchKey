#pragma once

#include "gesture_recognizer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace touchkey {

struct VirtualKeyOption {
    uint16_t vk;
    const wchar_t* label;
};

const std::vector<VirtualKeyOption>& GetVirtualKeyCatalog();
std::wstring VirtualKeyDisplayName(uint16_t vk);
std::wstring FormatHotkeyText(const HotkeySpec& hk);
std::wstring ActionTypeDisplayName(ActionType actionType);
std::wstring RuleActionDisplayText(const GestureRule& rule);

std::wstring GetProcessExeLowerFromHwnd(HWND hwnd);
std::wstring GetForegroundProcessExeLower();
std::vector<std::wstring> EnumerateRunningUserProcesses();

enum class NativeShortcutKind {
    None = 0,
    ToggleDesktop,
    TaskView,
    ScreenClip,
    LockScreen,
    SwitchWindowNext,
    SwitchWindowPrev,
    CloseForeground
};

NativeShortcutKind ClassifyNativeShortcut(const HotkeySpec& hk, bool isElevated = false);
bool IsWindowProcessElevated(HWND hwnd);
bool IsShellWindowClassName(const std::wstring& className);

struct VirtualTouchpadWindowInfo {
    std::wstring topClass;
    std::wstring topTitle;
    std::wstring topExeLower;
    bool topIsTopMost = false;
    std::wstring childClass;
    std::wstring childTitle;
    std::wstring childExeLower;
};

// Returns match priority (> 0 means Virtual Touchpad candidate; higher = stronger match; 0 = not a match).
int ScoreVirtualTouchpadWindow(const VirtualTouchpadWindowInfo& info);

using CheatSheetToggleFn = void(*)();
void SetCheatSheetToggleHandler(CheatSheetToggleFn fn);

using MouseClickFinishFn = void(*)();
void SetMouseClickFinishHandler(MouseClickFinishFn fn);

using ActionAsyncErrorFn = void(*)(const std::wstring& errorText);
void SetActionAsyncErrorHandler(ActionAsyncErrorFn fn);

void InitActionExecutor();
void ShutdownActionExecutor();

struct MouseScrollSpec {
    bool valid = false;
    bool horizontal = false;
    int delta = 0; // signed multiples of WHEEL_DELTA (120)
};

bool IsMouseClickAction(ActionType actionType);
bool IsMouseScrollAction(ActionType actionType);
MouseScrollSpec GetMouseScrollSpec(ActionType actionType, int notches = 1);
bool ExecuteMouseScrollImmediate(ActionType actionType, int notches, HWND foregroundHwnd,
                                 std::wstring& outError, const POINT* targetScreenPt = nullptr);
bool ExecuteHotkeyImmediate(const HotkeySpec& hk, HWND foregroundHwnd, std::wstring& outError);
bool ExecuteAction(const GestureRule& rule, HWND foregroundHwnd, std::wstring& outError,
                   const POINT* clickScreenPt = nullptr, bool allowElevatedRunCommand = false);

} // namespace touchkey
