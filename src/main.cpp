#include "action_executor.h"
#include "app_state.h"
#include "autostart.h"
#include "cheatsheet_overlay.h"
#include "config.h"
#include "presets.h"
#include "settings_window.h"
#include "tray_and_toast.h"
#include "trigger_bar.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <sddl.h>
#include <shellapi.h>

#include <cstring>
#include <string>
#include <vector>

namespace touchkey {

namespace {

constexpr wchar_t kHostWindowClass[] = L"TouchKey_Host_MessageWindow";
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\TouchKey_SingleInstance_Mutex";
constexpr UINT_PTR kWatchdogTimerId = 100;
constexpr UINT_PTR kArrowRepeatTimerId = 101;

enum {
    IDM_OPEN_SETTINGS = 3001,
    IDM_TOGGLE_ENABLED = 3002,
    IDM_TOGGLE_CHEATSHEET = 3003,
    IDM_ELEVATE = 3004,
    IDM_TOUCH_SETTINGS = 3005,
    IDM_AUTOSTART = 3006,
    IDM_EXIT = 3007,
    IDM_TOGGLE_TRIGGER_BAR = 3008,
    IDM_TOGGLE_BAR_COLLAPSE = 3009,
};

AppContext g_ctx;
HICON g_iconOn = nullptr;
HICON g_iconOff = nullptr;
std::wstring g_lastCheatSheetFg;
UINT g_fgPollTick = 0;
UINT g_msgTaskbarCreated = 0;
uint64_t g_lastTriggeredRuleId = 0;
uint64_t g_lastTriggeredTickMs = 0;
constexpr uint64_t kRuleCooldownMs = 350;

std::wstring BuildTrayTip(const AppContext& ctx) {
    return ctx.config.enabled ? L"TouchKey · 触屏手势（运行中）" : L"TouchKey · 触屏手势（已暂停）";
}

void UpdateTrayState(AppContext* ctx) {
    if (!ctx || !ctx->hostHwnd) return;
    HICON icon = ctx->config.enabled ? g_iconOn : g_iconOff;
    UpdateTrayIcon(ctx->hostHwnd, icon, BuildTrayTip(*ctx));
}

void OnConfigChanged(AppContext* ctx) {
    UpdateTrayState(ctx);
    if (ctx) {
        ApplyTriggerBarConfig(ctx->config);
        RefreshCheatSheetOverlayIfVisible(ctx->config, g_lastCheatSheetFg);
    }
}

void OnTriggerBarLayoutChanged(bool collapsed, float xRatio, float yRatio) {
    g_ctx.config.triggerBarCollapsed = collapsed;
    g_ctx.config.triggerBarXRatio = xRatio;
    g_ctx.config.triggerBarYRatio = yRatio;
    SaveConfig(g_ctx.config);
}

void ShowHubQuickMenu(int screenX, int screenY) {
    if (!g_ctx.hostHwnd) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_OPEN_SETTINGS, L"打开设置...");
    AppendMenuW(menu, MF_STRING | (g_ctx.config.enabled ? MF_CHECKED : 0), IDM_TOGGLE_ENABLED,
                g_ctx.config.enabled ? L"暂停手势识别" : L"恢复手势识别");
    AppendMenuW(menu, MF_STRING | (IsCheatSheetOverlayVisible() ? MF_CHECKED : 0), IDM_TOGGLE_CHEATSHEET,
                L"显示/隐藏全局手势说明");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_BAR_COLLAPSE,
                g_ctx.config.triggerBarCollapsed ? L"展开悬浮条" : L"收起悬浮条");
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_TRIGGER_BAR, L"隐藏悬浮条");
    AppendMenuW(menu, MF_STRING, IDM_TOUCH_SETTINGS, L"系统手势提示...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出 TouchKey");

    const UINT alignFlag = (screenX >= GetSystemMetrics(SM_CXSCREEN) / 2) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    SetForegroundWindow(g_ctx.hostHwnd);
    TrackPopupMenu(menu, alignFlag | TPM_TOPALIGN | TPM_RIGHTBUTTON,
                   screenX, screenY, 0, g_ctx.hostHwnd, nullptr);
    PostMessageW(g_ctx.hostHwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void ReleaseActiveTriggerChannel() {
    if (g_ctx.hostHwnd) {
        KillTimer(g_ctx.hostHwnd, kArrowRepeatTimerId);
    }
    g_ctx.arrowController.Reset();
    g_ctx.arrowModeSuppressesRelease = false;
    g_ctx.holdHintVisible = false;
    if (g_ctx.activeChannel != TriggerChannel::None) {
        g_ctx.activeChannel = TriggerChannel::None;
        g_ctx.activeHoldContactId = 0;
        g_ctx.channelTracker.Reset();
        SetTriggerBarActiveChannel(TriggerChannel::None, g_ctx.config, L"", false);
    }
}

void DispatchContinuousArrowStep(AppContext* ctx,
                                 TriggerChannel ch,
                                 int fingerCount,
                                 DirectionType dir,
                                 HWND fgHwnd,
                                 const std::wstring& fgExe) {
    if (!ctx || !ctx->config.enabled) return;
    const int idx = FindMatchingArrowDirectionRule(ctx->config.rules, ch, fingerCount, dir, fgExe);
    if (idx < 0 || static_cast<size_t>(idx) >= ctx->config.rules.size()) {
        return;
    }
    const auto& rule = ctx->config.rules[static_cast<size_t>(idx)];
    std::wstring err;
    if (ExecuteHotkeyImmediate(rule.hotkey, fgHwnd, err)) {
        ctx->lastMatched = true;
        ctx->lastDiagnosticText = L"持续滑动: " + RuleActionDisplayText(rule);
    } else if (!err.empty()) {
        ctx->lastMatched = false;
        ctx->lastDiagnosticText = L"执行失败: " + err;
    }
    RefreshDiagnosticCanvas(ctx);
}

void OnRequestExit(AppContext* ctx) {
    if (ctx && ctx->hostHwnd) {
        PostMessageW(ctx->hostHwnd, WM_CLOSE, 0, 0);
    }
}

void OnShowToast(AppContext* ctx, const std::wstring& text, bool isSuccess) {
    if (ctx && ctx->config.toastEnabled) {
        ShowToastMessage(text, isSuccess, 950);
    }
}

void ProcessCompletedStroke(AppContext* ctx, const CompletedStroke& stroke, HWND overrideFgHwnd = nullptr, const std::wstring& overrideFgExe = L"") {
    if (!ctx) return;

    // If the Rule Editor modal is open in Custom Recording mode, route stroke there and skip rule firing.
    if (ctx->globalRulesPausedByEditor) {
        NotifyEditorRawStroke(ctx, stroke, {}, 0);
        return;
    }

    if (!ctx->config.enabled) {
        return;
    }

    HWND fgHwnd = overrideFgHwnd ? overrideFgHwnd : GetForegroundWindow();
    std::wstring fgExe = !overrideFgExe.empty() ? overrideFgExe : GetProcessExeLowerFromHwnd(fgHwnd);
    DWORD fgPid = 0;
    if (fgHwnd) {
        GetWindowThreadProcessId(fgHwnd, &fgPid);
    }
    if ((fgHwnd == nullptr || fgPid == GetCurrentProcessId()) && ctx->lastRealFgHwnd && IsWindow(ctx->lastRealFgHwnd)) {
        fgHwnd = ctx->lastRealFgHwnd;
        fgExe = ctx->lastRealFgExe;
    }
    const RecognitionResult res = EvaluateCompletedStroke(stroke, fgExe,
                                                          ctx->config.rules, ctx->config.minScore);

    ctx->lastStroke = stroke.points;
    ctx->lastScore = res.score;
    ctx->lastMatched = res.matched;
    ctx->lastDiagnosticText = res.detectedLabel;

    if (res.matched && res.ruleIndex >= 0 && static_cast<size_t>(res.ruleIndex) < ctx->config.rules.size()) {
        const auto& rule = ctx->config.rules[static_cast<size_t>(res.ruleIndex)];
        const uint64_t nowMs = GetTickCount64();
        if (rule.id == g_lastTriggeredRuleId && nowMs >= g_lastTriggeredTickMs &&
            (nowMs - g_lastTriggeredTickMs) < kRuleCooldownMs) {
            LogLine(L"防抖忽略 350ms 内重复触发 [" + rule.name + L"]");
            RefreshDiagnosticCanvas(ctx);
            return;
        }
        g_lastTriggeredRuleId = rule.id;
        g_lastTriggeredTickMs = nowMs;

        std::wstring err;
        const bool ok = ExecuteAction(rule, fgHwnd, err);
        const std::wstring toastText = rule.name + L"  →  " + RuleActionDisplayText(rule);
        if (ok) {
            ctx->lastDiagnosticText = L"命中: " + toastText;
            LogLine(L"触发规则 [" + rule.name + L"] (" + RuleGestureDisplayText(rule) +
                    L", score=" + std::to_wstring(res.score) + L", fg=" + fgExe + L")");
            if (ctx->config.toastEnabled && rule.actionType != ActionType::ToggleCheatSheet) {
                ShowToastMessage(toastText, true, 950);
            }
        } else {
            ctx->lastDiagnosticText = L"执行失败: " + err;
            LogLine(L"规则执行失败 [" + rule.name + L"]: " + err);
            if (ctx->config.toastEnabled) {
                ShowToastMessage(L"执行失败: " + err, false, 1400);
            }
        }
    } else if (!res.matched && stroke.fingerCount >= 2) {
        LogLine(L"未命中手势: " + res.detectedLabel +
                L" (pts=" + std::to_wstring(stroke.points.size()) +
                L", dur=" + std::to_wstring(stroke.durationMs) +
                L"ms, fg=" + fgExe + L")");
    }

    RefreshDiagnosticCanvas(ctx);
}

void ShowTrayContextMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_OPEN_SETTINGS, L"打开设置...");
    AppendMenuW(menu, MF_STRING | (g_ctx.config.enabled ? MF_CHECKED : 0), IDM_TOGGLE_ENABLED,
                g_ctx.config.enabled ? L"启用手势识别" : L"恢复手势识别");
    AppendMenuW(menu, MF_STRING | (IsCheatSheetOverlayVisible() ? MF_CHECKED : 0), IDM_TOGGLE_CHEATSHEET,
                L"显示/隐藏手势说明");
    AppendMenuW(menu, MF_STRING | (g_ctx.config.triggerBarVisible ? MF_CHECKED : 0), IDM_TOGGLE_TRIGGER_BAR,
                L"显示悬浮触发条");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g_ctx.isElevated ? (MF_GRAYED | MF_CHECKED) : 0), IDM_ELEVATE,
                g_ctx.isElevated ? L"已以管理员身份运行" : L"以管理员身份重启");
    AppendMenuW(menu, MF_STRING, IDM_TOUCH_SETTINGS, L"系统手势提示...");
    AppendMenuW(menu, MF_STRING | (IsAutostartEnabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L"开机自启");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出");

    SetMenuDefaultItem(menu, IDM_OPEN_SETTINGS, FALSE);
    POINT pt = {};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK HostWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_msgTaskbarCreated != 0 && msg == g_msgTaskbarCreated) {
        HICON icon = g_ctx.config.enabled ? g_iconOn : g_iconOff;
        InitTrayIcon(hwnd, WM_TK_TRAY, icon, BuildTrayTip(g_ctx));
        ApplyTriggerBarConfig(g_ctx.config);
        LogLine(L"TaskbarCreated: 已重建系统托盘图标");
        return 0;
    }
    switch (msg) {
    case WM_INPUT: {
        const uint64_t nowMs = GetTickCount64();
        std::vector<TouchFrame> frames;
        if (g_ctx.hidParser.HandleRawInput(lParam, nowMs, frames)) {
            for (const auto& frame : frames) {
                if (IsTriggerBarHubInteracting()) {
                    continue;
                }

                // Try locking onto a held color button on the floating trigger bar.
                if (g_ctx.activeChannel == TriggerChannel::None &&
                    !g_ctx.globalRulesPausedByEditor &&
                    g_ctx.config.enabled &&
                    g_ctx.config.triggerBarVisible &&
                    !g_ctx.config.triggerBarCollapsed &&
                    (!g_ctx.tracker.IsActive() || frame.contacts.size() == 1)) {
                    for (const auto& c : frame.contacts) {
                        const TriggerChannel hit = HitTestTriggerBarColorButton(c.x, c.y, frame.aspectRatio);
                        if (hit != TriggerChannel::None) {
                            const float aspect = (frame.aspectRatio > 0.1f) ? frame.aspectRatio : 1.0f;
                            const float screenW = static_cast<float>(std::max(1, GetSystemMetrics(SM_CXSCREEN)));
                            g_ctx.activeChannel = hit;
                            g_ctx.activeHoldContactId = c.id;
                            g_ctx.holdOriginPxX = (c.x / aspect) * screenW;
                            g_ctx.holdHintVisible = false;
                            g_ctx.lastChannelFrameMs = nowMs;
                            g_ctx.arrowController.Reset();
                            g_ctx.arrowModeSuppressesRelease = false;

                            HWND fg = GetForegroundWindow();
                            DWORD fgPid = 0;
                            if (fg) GetWindowThreadProcessId(fg, &fgPid);
                            if (fg && fgPid != GetCurrentProcessId()) {
                                g_ctx.lastRealFgHwnd = fg;
                                g_ctx.lastRealFgExe = GetProcessExeLowerFromHwnd(fg);
                            }

                            g_ctx.tracker.Reset();
                            g_ctx.channelTracker.Reset();
                            SetTriggerBarActiveChannel(hit, g_ctx.config, g_ctx.lastRealFgExe, false);
                            SetTimer(hwnd, kArrowRepeatTimerId, 40, nullptr);
                            break;
                        }
                    }
                }

                // Held color channel mode: joystick-push peeks hint; strip hold finger, track drawing hand.
                if (g_ctx.activeChannel != TriggerChannel::None) {
                    g_ctx.lastChannelFrameMs = nowMs;
                    bool holdStillPresent = false;
                    TouchContact holdContact = {};
                    TouchFrame drawingFrame;
                    drawingFrame.timestampMs = frame.timestampMs;
                    drawingFrame.aspectRatio = frame.aspectRatio;
                    for (const auto& c : frame.contacts) {
                        if (c.id == g_ctx.activeHoldContactId) {
                            holdStillPresent = true;
                            holdContact = c;
                        } else {
                            drawingFrame.contacts.push_back(c);
                        }
                    }

                    if (holdStillPresent) {
                        const float aspect = (frame.aspectRatio > 0.1f) ? frame.aspectRatio : 1.0f;
                        const float screenW = static_cast<float>(std::max(1, GetSystemMetrics(SM_CXSCREEN)));
                        const float curHoldPxX = (holdContact.x / aspect) * screenW;
                        const float dxPx = curHoldPxX - g_ctx.holdOriginPxX;
                        SetTriggerBarJoystickOffset(dxPx);

                        const UINT dpi = GetDpiForSystem();
                        const float showPx = static_cast<float>(MulDiv(18, static_cast<int>(dpi), 96));
                        const float hidePx = static_cast<float>(MulDiv(8, static_cast<int>(dpi), 96));
                        const bool nextHint = UpdateJoystickHintState(g_ctx.holdHintVisible, dxPx, showPx, hidePx);
                        if (nextHint != g_ctx.holdHintVisible) {
                            g_ctx.holdHintVisible = nextHint;
                            SetTriggerBarChannelHintVisible(nextHint, g_ctx.config, g_ctx.lastRealFgExe);
                        }

                        if (drawingFrame.contacts.size() >= 2 && !g_ctx.arrowModeSuppressesRelease) {
                            g_ctx.arrowController.Reset();
                        }

                        CompletedStroke completed;
                        const bool finished = g_ctx.channelTracker.PushFrame(drawingFrame, completed);
                        UpdateTriggerBarLiveTrail(g_ctx.channelTracker.LiveCentroidStroke(), frame.aspectRatio);

                        if (!finished &&
                            g_ctx.channelTracker.IsActive() &&
                            g_ctx.channelTracker.PeakFingerCount() == 1 &&
                            !g_ctx.channelTracker.LiveCentroidStroke().empty() &&
                            HasAnyArrowDirectionRule(g_ctx.config.rules, g_ctx.activeChannel, 1, g_ctx.lastRealFgExe)) {
                            const ContinuousArrowEvent ev = g_ctx.arrowController.OnPoint(
                                g_ctx.channelTracker.LiveCentroidStroke().back(), nowMs);
                            if (ev.engaged) {
                                g_ctx.arrowModeSuppressesRelease = true;
                            }
                            if (ev.fireNow) {
                                DispatchContinuousArrowStep(&g_ctx, g_ctx.activeChannel, 1,
                                                            ev.direction, g_ctx.lastRealFgHwnd, g_ctx.lastRealFgExe);
                            }
                        }

                        if (finished) {
                            const bool wasArrowMode = g_ctx.arrowModeSuppressesRelease;
                            g_ctx.arrowController.Reset();
                            g_ctx.arrowModeSuppressesRelease = false;
                            ClearTriggerBarLiveTrail();
                            if (!wasArrowMode) {
                                completed.triggerChannel = g_ctx.activeChannel;
                                ProcessCompletedStroke(&g_ctx, completed, g_ctx.lastRealFgHwnd, g_ctx.lastRealFgExe);
                            }
                        }
                    } else {
                        KillTimer(hwnd, kArrowRepeatTimerId);
                        CompletedStroke completed;
                        const TriggerChannel releasedCh = g_ctx.activeChannel;
                        const HWND savedHwnd = g_ctx.lastRealFgHwnd;
                        const std::wstring savedExe = g_ctx.lastRealFgExe;
                        const bool wasArrowMode = g_ctx.arrowModeSuppressesRelease;
                        g_ctx.arrowController.Reset();
                        g_ctx.arrowModeSuppressesRelease = false;
                        g_ctx.holdHintVisible = false;
                        const bool finished = g_ctx.channelTracker.ForceFinish(nowMs, completed);
                        g_ctx.activeChannel = TriggerChannel::None;
                        g_ctx.activeHoldContactId = 0;
                        SetTriggerBarActiveChannel(TriggerChannel::None, g_ctx.config, L"", false);
                        if (finished && !wasArrowMode) {
                            completed.triggerChannel = releasedCh;
                            ProcessCompletedStroke(&g_ctx, completed, savedHwnd, savedExe);
                        }
                    }
                    continue;
                }

                CompletedStroke completed;
                const bool finished = g_ctx.tracker.PushFrame(frame, completed);
                g_ctx.liveContacts = g_ctx.tracker.LastContacts();
                g_ctx.liveCentroid = g_ctx.tracker.LiveCentroidStroke();

                if (g_ctx.globalRulesPausedByEditor) {
                    if (finished) {
                        NotifyEditorRawStroke(&g_ctx, completed, {}, 0);
                    } else {
                        CompletedStroke empty;
                        NotifyEditorRawStroke(&g_ctx, empty, g_ctx.liveCentroid,
                                              static_cast<int>(frame.contacts.size()));
                    }
                } else {
                    if (finished) {
                        ProcessCompletedStroke(&g_ctx, completed);
                    } else {
                        RefreshDiagnosticCanvas(&g_ctx);
                    }
                }
            }
        }
        return 0;
    }
    case WM_TIMER: {
        if (wParam == kArrowRepeatTimerId) {
            if (g_ctx.activeChannel != TriggerChannel::None &&
                g_ctx.channelTracker.IsActive() &&
                g_ctx.channelTracker.PeakFingerCount() == 1 &&
                HasAnyArrowDirectionRule(g_ctx.config.rules, g_ctx.activeChannel, 1, g_ctx.lastRealFgExe)) {
                const ContinuousArrowEvent ev = g_ctx.arrowController.OnTick(GetTickCount64());
                if (ev.engaged) {
                    g_ctx.arrowModeSuppressesRelease = true;
                }
                if (ev.fireNow) {
                    DispatchContinuousArrowStep(&g_ctx, g_ctx.activeChannel, 1,
                                                ev.direction, g_ctx.lastRealFgHwnd, g_ctx.lastRealFgExe);
                }
            }
            return 0;
        }
        if (wParam == kWatchdogTimerId) {
            const uint64_t nowMs = GetTickCount64();
            if (g_ctx.activeChannel != TriggerChannel::None &&
                nowMs >= g_ctx.lastChannelFrameMs &&
                (nowMs - g_ctx.lastChannelFrameMs) > 2500) {
                ReleaseActiveTriggerChannel();
                LogLine(L"悬浮条通道按住超时（2.5s），已自动释放");
            }
            CompletedStroke completed;
            if (g_ctx.tracker.OnTimeout(nowMs, completed)) {
                g_ctx.liveContacts.clear();
                g_ctx.liveCentroid.clear();
                ProcessCompletedStroke(&g_ctx, completed);
            }
            if (IsCheatSheetOverlayVisible() && ((++g_fgPollTick % 3) == 0)) {
                const std::wstring fg = GetForegroundProcessExeLower();
                if (!fg.empty() && fg != L"touchkey.exe" && fg != g_lastCheatSheetFg) {
                    g_lastCheatSheetFg = fg;
                    RefreshCheatSheetOverlayIfVisible(g_ctx.config, g_lastCheatSheetFg);
                }
            }
        }
        return 0;
    }
    case WM_TK_TRAY: {
        const UINT evt = LOWORD(lParam);
        if (evt == WM_LBUTTONUP || evt == WM_LBUTTONDBLCLK) {
            OpenSettingsWindow(&g_ctx);
        } else if (evt == WM_RBUTTONUP || evt == WM_CONTEXTMENU) {
            ShowTrayContextMenu(hwnd);
        }
        return 0;
    }
    case WM_TK_SHOW_SETTINGS:
        OpenSettingsWindow(&g_ctx);
        return 0;
    case WM_TK_TOGGLE_CHEATSHEET: {
        const std::wstring fg = GetForegroundProcessExeLower();
        if (!fg.empty() && fg != L"touchkey.exe") {
            g_lastCheatSheetFg = fg;
        }
        ToggleCheatSheetOverlay(g_ctx.config, g_lastCheatSheetFg);
        return 0;
    }
    case WM_COMMAND: {
        switch (LOWORD(wParam)) {
        case IDM_OPEN_SETTINGS:
            OpenSettingsWindow(&g_ctx);
            return 0;
        case IDM_TOGGLE_ENABLED:
            g_ctx.config.enabled = !g_ctx.config.enabled;
            SaveConfig(g_ctx.config);
            UpdateTrayState(&g_ctx);
            RefreshSettingsControls(&g_ctx);
            if (g_ctx.config.toastEnabled) {
                ShowToastMessage(g_ctx.config.enabled ? L"TouchKey 已恢复" : L"TouchKey 已暂停",
                                 g_ctx.config.enabled, 850);
            }
            return 0;
        case IDM_TOGGLE_CHEATSHEET:
            PostMessageW(hwnd, WM_TK_TOGGLE_CHEATSHEET, 0, 0);
            return 0;
        case IDM_TOGGLE_TRIGGER_BAR:
            g_ctx.config.triggerBarVisible = !g_ctx.config.triggerBarVisible;
            if (!g_ctx.config.triggerBarVisible) {
                ReleaseActiveTriggerChannel();
            }
            SaveConfig(g_ctx.config);
            ApplyTriggerBarConfig(g_ctx.config);
            RefreshSettingsControls(&g_ctx);
            return 0;
        case IDM_TOGGLE_BAR_COLLAPSE:
            g_ctx.config.triggerBarCollapsed = !g_ctx.config.triggerBarCollapsed;
            SaveConfig(g_ctx.config);
            ApplyTriggerBarConfig(g_ctx.config);
            return 0;
        case IDM_ELEVATE:
            if (!g_ctx.isElevated && RestartAsAdmin(hwnd)) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;
        case IDM_TOUCH_SETTINGS:
            OpenSystemGesturesDialog(&g_ctx, g_ctx.settingsHwnd);
            return 0;
        case IDM_AUTOSTART: {
            const bool cur = IsAutostartEnabled();
            SetAutostartEnabled(!cur);
            RefreshSettingsControls(&g_ctx);
            return 0;
        }
        case IDM_EXIT:
            PostMessageW(hwnd, WM_CLOSE, 0, 0);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (g_ctx.settingsHwnd && IsWindow(g_ctx.settingsHwnd)) {
            DestroyWindow(g_ctx.settingsHwnd);
        }
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, kWatchdogTimerId);
        KillTimer(hwnd, kArrowRepeatTimerId);
        RemoveTrayIcon(hwnd);
        DestroyTriggerBar();
        DestroyCheatSheetOverlay();
        DestroyToastWindow();
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool HasArg(LPWSTR cmdLine, const wchar_t* flag) {
    return cmdLine && flag && wcsstr(cmdLine, flag) != nullptr;
}

HANDLE AcquireSingleInstanceMutex(bool& outAlreadyRunning) {
    outAlreadyRunning = false;

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;
    PSECURITY_DESCRIPTOR sd = nullptr;
    SECURITY_ATTRIBUTES* saPtr = nullptr;

    // Allow authenticated users (same user across Medium/High integrity levels) to open/check the mutex.
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            L"D:(A;;0x001F0001;;;AU)", SDDL_REVISION_1, &sd, nullptr) && sd) {
        sa.lpSecurityDescriptor = sd;
        saPtr = &sa;
    }

    HANDLE h = CreateMutexW(saPtr, TRUE, kSingleInstanceMutex);
    const DWORD err = GetLastError();
    if (sd) {
        LocalFree(sd);
    }

    if (!h && err == ERROR_ACCESS_DENIED) {
        outAlreadyRunning = true;
        return nullptr;
    }
    if (h && err == ERROR_ALREADY_EXISTS) {
        outAlreadyRunning = true;
        return h;
    }
    return h;
}

} // namespace

} // namespace touchkey

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, LPWSTR lpCmdLine, int) {
    using namespace touchkey;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    const bool elevatedRestart = HasArg(lpCmdLine, L"--elevated-restart");
    const bool startMinimized = HasArg(lpCmdLine, L"--minimized");

    bool alreadyRunning = false;
    HANDLE mutex = AcquireSingleInstanceMutex(alreadyRunning);
    if (alreadyRunning && elevatedRestart) {
        // Wait up to 3s for the previous non-elevated instance to exit cleanly.
        for (int i = 0; i < 30; ++i) {
            Sleep(100);
            if (mutex) {
                CloseHandle(mutex);
                mutex = nullptr;
            }
            mutex = AcquireSingleInstanceMutex(alreadyRunning);
            if (!alreadyRunning) {
                break;
            }
        }
    }
    if (alreadyRunning) {
        HWND existing = FindWindowW(kHostWindowClass, nullptr);
        if (existing) {
            AllowSetForegroundWindow(ASFW_ANY);
            PostMessageW(existing, WM_TK_SHOW_SETTINGS, 0, 0);
        }
        if (mutex) CloseHandle(mutex);
        return 0;
    }
    if (!mutex) {
        return 1;
    }

    INITCOMMONCONTROLSEX icc = {};
    icc.dwSize = sizeof(icc);
    icc.dwICC = ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gdiInput;
    ULONG_PTR gdiToken = 0;
    Gdiplus::GdiplusStartup(&gdiToken, &gdiInput, nullptr);

    g_ctx.hInstance = hInstance;
    g_ctx.isElevated = IsProcessElevated();
    g_ctx.onConfigChanged = OnConfigChanged;
    g_ctx.onRequestExit = OnRequestExit;
    g_ctx.onShowToast = OnShowToast;
    g_ctx.channelTracker.SetAllowSingleFingerAnywhere(true);

    const std::wstring cfgPath = GetConfigFilePath();
    const bool cfgMissing = (GetFileAttributesW(cfgPath.c_str()) == INVALID_FILE_ATTRIBUTES);
    if (!LoadConfig(g_ctx.config, cfgPath) && cfgMissing) {
        PopulateFirstRunDefaultRules(g_ctx.config);
        SaveConfig(g_ctx.config, cfgPath);
        LogLine(L"首次运行：已写入 " + std::to_wstring(g_ctx.config.rules.size()) + L" 条默认常用手势规则");
    }
    LogLine(L"TouchKey 启动 (elevated=" + std::wstring(g_ctx.isElevated ? L"true" : L"false") +
            L", rules=" + std::to_wstring(g_ctx.config.rules.size()) +
            L", config=" + cfgPath + L")");

    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = HostWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kHostWindowClass;
    RegisterClassExW(&wc);

    // Note: Use a hidden top-level window (not HWND_MESSAGE) so FindWindowW works reliably
    // and tray notifications work cleanly across Windows versions.
    HWND hostHwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kHostWindowClass,
        L"TouchKeyHost",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr);
    if (!hostHwnd) {
        LogLine(L"创建宿主窗口失败");
        Gdiplus::GdiplusShutdown(gdiToken);
        CloseHandle(mutex);
        return 1;
    }
    g_ctx.hostHwnd = hostHwnd;

    // Allow non-elevated instances, installer shutdown, and Explorer TaskbarCreated broadcasts through UIPI when elevated.
    ChangeWindowMessageFilterEx(hostHwnd, WM_TK_SHOW_SETTINGS, MSGFLT_ALLOW, nullptr);
    ChangeWindowMessageFilterEx(hostHwnd, WM_CLOSE, MSGFLT_ALLOW, nullptr);
    if (g_msgTaskbarCreated != 0) {
        ChangeWindowMessageFilterEx(hostHwnd, g_msgTaskbarCreated, MSGFLT_ALLOW, nullptr);
    }

    if (!g_ctx.hidParser.Register(hostHwnd)) {
        LogLine(L"注册 Raw Input 失败: " + g_ctx.hidParser.LastError());
    }

    InitToastWindow(hInstance);
    InitCheatSheetOverlay(hInstance);
    TriggerBarCallbacks tbCb;
    tbCb.onLayoutChanged = OnTriggerBarLayoutChanged;
    tbCb.onRequestQuickMenu = ShowHubQuickMenu;
    InitTriggerBar(hInstance, hostHwnd, tbCb);
    ApplyTriggerBarConfig(g_ctx.config);
    SetCheatSheetToggleHandler([]() {
        if (g_ctx.hostHwnd) {
            PostMessageW(g_ctx.hostHwnd, WM_TK_TOGGLE_CHEATSHEET, 0, 0);
        }
    });
    g_iconOn = CreateAppTrayIcon(true);
    g_iconOff = CreateAppTrayIcon(false);
    if (!InitTrayIcon(hostHwnd, WM_TK_TRAY, g_ctx.config.enabled ? g_iconOn : g_iconOff, BuildTrayTip(g_ctx))) {
        LogLine(L"初始化系统托盘图标失败");
    }

    SetTimer(hostHwnd, kWatchdogTimerId, 100, nullptr);

    if (!startMinimized) {
        OpenSettingsWindow(&g_ctx);
    }

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (g_iconOn) DestroyIcon(g_iconOn);
    if (g_iconOff) DestroyIcon(g_iconOff);
    Gdiplus::GdiplusShutdown(gdiToken);
    CloseHandle(mutex);
    LogLine(L"TouchKey 已退出");
    return 0;
}
