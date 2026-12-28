#include "action_executor.h"
#include "app_state.h"
#include "autostart.h"
#include "cheatsheet_overlay.h"
#include "config.h"
#include "presets.h"
#include "settings_window.h"
#include "tray_and_toast.h"
#include "trigger_bar.h"
#include "ui_draw.h"
#include "win_raii.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <sddl.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace touchkey {

namespace {

constexpr wchar_t kHostWindowClass[] = L"TouchKey_Host_MessageWindow";
constexpr wchar_t kSingleInstanceMutex[] = L"Local\\TouchKey_SingleInstance_Mutex";
constexpr UINT_PTR kWatchdogTimerId = 100;
constexpr UINT_PTR kArrowRepeatTimerId = 101;
constexpr UINT_PTR kTapFlushTimerId = 102;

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
HWINEVENTHOOK g_fgEventHook = nullptr;
bool g_watchdogRunning = false;
std::wstring g_lastCheatSheetFg;
UINT g_msgTaskbarCreated = 0;
uint64_t g_lastTriggeredRuleId = 0;
uint64_t g_lastTriggeredTickMs = 0;
constexpr uint64_t kRuleCooldownMs = 350;
constexpr uint64_t kMouseClickCooldownMs = 80;
bool g_hasContinuousToast = false;
DirectionType g_lastContinuousToastDir = DirectionType::Right;
uint64_t g_lastContinuousToastMs = 0;
int g_mouseClickInFlight = 0;
HWND g_pendingTapFgHwnd = nullptr;
std::wstring g_pendingTapFgExe;
std::vector<TouchFrame> g_inputFramesBuf;

std::wstring BuildTrayTip(const AppContext& ctx) {
    return ctx.config.enabled ? L"TouchKey · 触屏手势（运行中）" : L"TouchKey · 触屏手势（已暂停）";
}

void UpdateTrayState(AppContext* ctx) {
    if (!ctx || !ctx->hostHwnd) return;
    HICON icon = ctx->config.enabled ? g_iconOn : g_iconOff;
    UpdateTrayIcon(ctx->hostHwnd, icon, BuildTrayTip(*ctx));
}

void UpdateWatchdogTimer(HWND hostHwnd) {
    if (!hostHwnd) return;
    const bool need = g_ctx.tracker.IsActive() || (g_ctx.activeChannel != TriggerChannel::None);
    if (need && !g_watchdogRunning) {
        SetTimer(hostHwnd, kWatchdogTimerId, 100, nullptr);
        g_watchdogRunning = true;
    } else if (!need && g_watchdogRunning) {
        KillTimer(hostHwnd, kWatchdogTimerId);
        g_watchdogRunning = false;
    }
}

void RefreshTrackedForeground(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd)) return;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return;

    const std::wstring exe = GetProcessExeLowerFromHwnd(hwnd);
    if (exe == L"touchkey.exe") return;

    g_ctx.lastRealFgHwnd = hwnd;
    g_ctx.lastRealFgExe = exe;
    if (!exe.empty() && exe != g_lastCheatSheetFg) {
        g_lastCheatSheetFg = exe;
        RefreshCheatSheetOverlayIfVisible(g_ctx.config, g_lastCheatSheetFg);
    }
}

void CALLBACK ForegroundWinEventProc(HWINEVENTHOOK, DWORD event, HWND hwnd,
                                     LONG idObject, LONG idChild, DWORD, DWORD) {
    if (event != EVENT_SYSTEM_FOREGROUND || idObject != OBJID_WINDOW || idChild != CHILDID_SELF) {
        return;
    }
    RefreshTrackedForeground(hwnd);
    EnsureTriggerBarTopmost();
}

void ReleaseActiveTriggerChannel();

void OnConfigChanged(AppContext* ctx) {
    UpdateTrayState(ctx);
    if (ctx) {
        if (!ctx->config.triggerBarVisible || ctx->config.triggerBarCollapsed) {
            ReleaseActiveTriggerChannel();
        }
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

    const RECT monRc = GetTouchMonitorRect();
    const int monMidX = monRc.left + (monRc.right - monRc.left) / 2;
    const UINT alignFlag = (screenX >= monMidX) ? TPM_RIGHTALIGN : TPM_LEFTALIGN;
    SetForegroundWindow(g_ctx.hostHwnd);
    TrackPopupMenu(menu, alignFlag | TPM_TOPALIGN | TPM_RIGHTBUTTON,
                   screenX, screenY, 0, g_ctx.hostHwnd, nullptr);
    PostMessageW(g_ctx.hostHwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

void ReleaseActiveTriggerChannel() {
    if (g_ctx.hostHwnd) {
        KillTimer(g_ctx.hostHwnd, kArrowRepeatTimerId);
        KillTimer(g_ctx.hostHwnd, kTapFlushTimerId);
    }
    CancelTriggerBarColorHold();
    ClearTriggerBarTintScrollHole();
    g_ctx.arrowController.Reset();
    g_ctx.tapDisambiguator.Reset();
    g_ctx.arrowActiveFingers = 0;
    g_ctx.arrowModeSuppressesRelease = false;
    g_hasContinuousToast = false;
    g_ctx.holdHintVisible = false;
    if (g_ctx.activeChannel != TriggerChannel::None) {
        g_ctx.activeChannel = TriggerChannel::None;
        g_ctx.channelTracker.Reset();
        SetTriggerBarActiveChannel(TriggerChannel::None, g_ctx.config, L"", false);
    }
    UpdateWatchdogTimer(g_ctx.hostHwnd);
}

void DispatchContinuousArrowStep(AppContext* ctx,
                                 TriggerChannel ch,
                                 int fingerCount,
                                 DirectionType dir,
                                 HWND fgHwnd,
                                 const std::wstring& fgExe);
void ProcessCompletedStroke(AppContext* ctx, const CompletedStroke& stroke,
                            HWND overrideFgHwnd, const std::wstring& overrideFgExe);

void ResolveTargetForeground(AppContext* ctx, HWND overrideFgHwnd, const std::wstring& overrideFgExe,
                             HWND& outHwnd, std::wstring& outExe) {
    HWND fgHwnd = (overrideFgHwnd && IsWindow(overrideFgHwnd)) ? overrideFgHwnd : GetForegroundWindow();
    std::wstring fgExe = (overrideFgHwnd && fgHwnd == overrideFgHwnd && !overrideFgExe.empty())
        ? overrideFgExe
        : GetProcessExeLowerFromHwnd(fgHwnd);

    DWORD fgPid = 0;
    if (fgHwnd) {
        GetWindowThreadProcessId(fgHwnd, &fgPid);
    }
    if ((fgHwnd == nullptr || !IsWindow(fgHwnd) || fgPid == GetCurrentProcessId()) &&
        ctx->lastRealFgHwnd && IsWindow(ctx->lastRealFgHwnd)) {
        fgHwnd = ctx->lastRealFgHwnd;
        fgExe = ctx->lastRealFgExe;
    }
    outHwnd = fgHwnd;
    outExe = std::move(fgExe);
}

void FlushPendingTap(AppContext* ctx) {
    if (!ctx) return;
    CompletedStroke pendingTap;
    if (ctx->tapDisambiguator.FlushPending(pendingTap)) {
        if (ctx->hostHwnd) {
            KillTimer(ctx->hostHwnd, kTapFlushTimerId);
        }
        ProcessCompletedStroke(ctx, pendingTap, g_pendingTapFgHwnd, g_pendingTapFgExe);
    }
}

void HandleCompletedStrokeWithTapSupport(AppContext* ctx,
                                         const CompletedStroke& stroke,
                                         HWND overrideFgHwnd,
                                         const std::wstring& overrideFgExe) {
    if (!ctx) return;
    if (ctx->globalRulesPausedByEditor) {
        ProcessCompletedStroke(ctx, stroke, overrideFgHwnd, overrideFgExe);
        return;
    }

    if (!stroke.isTap) {
        FlushPendingTap(ctx);
        ProcessCompletedStroke(ctx, stroke, overrideFgHwnd, overrideFgExe);
        return;
    }

    HWND fgHwnd = nullptr;
    std::wstring fgExe;
    ResolveTargetForeground(ctx, overrideFgHwnd, overrideFgExe, fgHwnd, fgExe);

    const bool waitForDouble = HasMatchingTapRuleKind(ctx->config.rules, stroke.triggerChannel,
                                                      stroke.fingerCount, GestureKind::DoubleTap, fgExe);
    const auto resolved = ctx->tapDisambiguator.SubmitTap(stroke, GetTickCount64(), waitForDouble);
    if (ctx->tapDisambiguator.HasPending()) {
        g_pendingTapFgHwnd = fgHwnd;
        g_pendingTapFgExe = fgExe;
        if (ctx->hostHwnd) {
            SetTimer(ctx->hostHwnd, kTapFlushTimerId, 30, nullptr);
        }
    } else if (ctx->hostHwnd) {
        KillTimer(ctx->hostHwnd, kTapFlushTimerId);
    }

    for (const auto& s : resolved) {
        ProcessCompletedStroke(ctx, s, fgHwnd, fgExe);
    }
}

void OnTriggerBarChannelHoldStart(TriggerChannel ch, float originScreenX) {
    const bool allowForEditor = (g_ctx.globalRulesPausedByEditor && g_ctx.editorAllowsChannelRecording);
    if ((!allowForEditor && g_ctx.globalRulesPausedByEditor) ||
        (!allowForEditor && !g_ctx.config.enabled) ||
        !g_ctx.config.triggerBarVisible ||
        g_ctx.config.triggerBarCollapsed) {
        CancelTriggerBarColorHold();
        return;
    }

    g_ctx.activeChannel = ch;
    g_ctx.holdOriginPxX = originScreenX;
    g_ctx.holdHintVisible = (!allowForEditor && g_ctx.config.triggerBarAutoShowHint);
    g_ctx.lastChannelFrameMs = GetTickCount64();
    g_ctx.arrowController.Reset();
    g_ctx.tapDisambiguator.Reset();
    g_ctx.arrowActiveFingers = 0;
    g_ctx.arrowModeSuppressesRelease = false;
    g_hasContinuousToast = false;

    HWND fg = GetForegroundWindow();
    RefreshTrackedForeground(fg);

    g_ctx.tracker.Reset();
    g_ctx.channelTracker.Reset();
    SetTriggerBarActiveChannel(ch, g_ctx.config, g_ctx.lastRealFgExe, g_ctx.holdHintVisible);
    if (g_ctx.hostHwnd && !allowForEditor) {
        SetTimer(g_ctx.hostHwnd, kArrowRepeatTimerId, 40, nullptr);
    }
    UpdateWatchdogTimer(g_ctx.hostHwnd);
}

void OnTriggerBarChannelHoldMove(float dxPx) {
    if (g_ctx.activeChannel == TriggerChannel::None) {
        return;
    }
    SetTriggerBarJoystickOffset(dxPx);

    if (g_ctx.globalRulesPausedByEditor && g_ctx.editorAllowsChannelRecording) {
        return;
    }
    if (g_ctx.config.triggerBarAutoShowHint) {
        return;
    }

    const UINT dpi = GetDpiForMonitorRect(GetTouchMonitorRect());
    const float showPx = static_cast<float>(MulDiv(18, static_cast<int>(dpi), 96));
    const float hidePx = static_cast<float>(MulDiv(8, static_cast<int>(dpi), 96));
    const bool nextHint = UpdateJoystickHintState(g_ctx.holdHintVisible, dxPx, showPx, hidePx);
    if (nextHint != g_ctx.holdHintVisible) {
        g_ctx.holdHintVisible = nextHint;
        SetTriggerBarChannelHintVisible(nextHint, g_ctx.config, g_ctx.lastRealFgExe);
    }
}

void OnTriggerBarChannelDrawFrame(const TouchFrame& drawingFrame) {
    if (g_ctx.activeChannel == TriggerChannel::None) {
        return;
    }
    const uint64_t nowMs = drawingFrame.timestampMs;
    g_ctx.lastChannelFrameMs = nowMs;

    CompletedStroke completed;
    const bool finished = g_ctx.channelTracker.PushFrame(drawingFrame, completed);
    UpdateTriggerBarLiveTrail(g_ctx.channelTracker.LiveCentroidStroke(), drawingFrame.aspectRatio);

    if (g_ctx.globalRulesPausedByEditor && g_ctx.editorAllowsChannelRecording) {
        if (finished) {
            completed.triggerChannel = g_ctx.activeChannel;
            ClearTriggerBarLiveTrail();
            NotifyEditorRawStroke(&g_ctx, completed, {}, 0);
        } else {
            CompletedStroke empty;
            NotifyEditorRawStroke(&g_ctx, empty, g_ctx.channelTracker.LiveCentroidStroke(),
                                  static_cast<int>(drawingFrame.contacts.size()));
        }
        return;
    }

    const int peakFingers = g_ctx.channelTracker.PeakFingerCount();
    const int curFingers = static_cast<int>(drawingFrame.contacts.size());
    if (!finished && g_ctx.channelTracker.IsActive()) {
        if (peakFingers != g_ctx.arrowActiveFingers) {
            if (!g_ctx.arrowModeSuppressesRelease) {
                g_ctx.arrowController.Reset();
                g_ctx.arrowActiveFingers = peakFingers;
            }
        }
        if ((peakFingers == 1 || peakFingers == 2) &&
            curFingers == peakFingers &&
            !g_ctx.channelTracker.LiveCentroidStroke().empty()) {
            const auto masks = CollectContinuousDirectionMasks(
                g_ctx.config.rules, g_ctx.activeChannel, peakFingers, g_ctx.lastRealFgExe);
            if (masks.allowedMask != 0) {
                const ContinuousArrowEvent ev = g_ctx.arrowController.OnPoint(
                    g_ctx.channelTracker.LiveCentroidStroke().back(), nowMs,
                    masks.allowedMask, masks.singleDirOnlyMask);
                if (ev.engaged) {
                    g_ctx.arrowModeSuppressesRelease = true;
                }
                if (ev.fireNow) {
                    HWND fgHwnd = nullptr;
                    std::wstring fgExe;
                    ResolveTargetForeground(&g_ctx, g_ctx.lastRealFgHwnd, g_ctx.lastRealFgExe, fgHwnd, fgExe);
                    DispatchContinuousArrowStep(&g_ctx, g_ctx.activeChannel, peakFingers,
                                                ev.direction, fgHwnd, fgExe);
                }
            }
        }
    }

    if (finished) {
        const bool wasArrowMode = g_ctx.arrowModeSuppressesRelease;
        g_ctx.arrowController.Reset();
        g_ctx.arrowActiveFingers = 0;
        g_ctx.arrowModeSuppressesRelease = false;
        g_hasContinuousToast = false;
        ClearTriggerBarTintScrollHole();
        ClearTriggerBarLiveTrail();
        if (!wasArrowMode) {
            completed.triggerChannel = g_ctx.activeChannel;
            HandleCompletedStrokeWithTapSupport(&g_ctx, completed, g_ctx.lastRealFgHwnd, g_ctx.lastRealFgExe);
        }
    }
}

POINT StrokePointToScreenPixel(const Point2D& pt, float screenAspect) {
    return NormalizedToMonitorPixel(pt, screenAspect, GetTouchMonitorRect());
}

void OnTriggerBarChannelHoldEnd() {
    if (g_ctx.activeChannel == TriggerChannel::None) {
        return;
    }
    if (g_ctx.hostHwnd) {
        KillTimer(g_ctx.hostHwnd, kArrowRepeatTimerId);
    }
    CompletedStroke completed;
    const TriggerChannel releasedCh = g_ctx.activeChannel;
    const HWND savedHwnd = g_ctx.lastRealFgHwnd;
    const std::wstring savedExe = g_ctx.lastRealFgExe;
    const bool wasArrowMode = g_ctx.arrowModeSuppressesRelease;
    const bool wasEditorRec = (g_ctx.globalRulesPausedByEditor && g_ctx.editorAllowsChannelRecording);
    g_ctx.arrowController.Reset();
    g_ctx.arrowActiveFingers = 0;
    g_ctx.arrowModeSuppressesRelease = false;
    g_hasContinuousToast = false;
    g_ctx.holdHintVisible = false;
    ClearTriggerBarTintScrollHole();
    const bool finished = g_ctx.channelTracker.ForceFinish(GetTickCount64(), completed);
    g_ctx.activeChannel = TriggerChannel::None;
    SetTriggerBarActiveChannel(TriggerChannel::None, g_ctx.config, L"", false);
    if (finished && !wasArrowMode) {
        completed.triggerChannel = releasedCh;
        if (wasEditorRec) {
            NotifyEditorRawStroke(&g_ctx, completed, {}, 0);
        } else {
            HandleCompletedStrokeWithTapSupport(&g_ctx, completed, savedHwnd, savedExe);
        }
    }
    if (!wasEditorRec) {
        FlushPendingTap(&g_ctx);
    }
    UpdateWatchdogTimer(g_ctx.hostHwnd);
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
    const uint64_t nowMs = GetTickCount64();
    bool ok = false;
    if (IsMouseScrollAction(rule.actionType)) {
        const auto& liveStroke = ctx->channelTracker.LiveCentroidStroke();
        const RECT monRc = GetTouchMonitorRect();
        const float aspect = static_cast<float>(std::max<int>(1, monRc.right - monRc.left)) /
                             static_cast<float>(std::max<int>(1, monRc.bottom - monRc.top));
        if (!liveStroke.empty()) {
            const POINT startPt = StrokePointToScreenPixel(liveStroke.front(), aspect);
            SetTriggerBarTintScrollHole(startPt.x, startPt.y);
            ok = ExecuteMouseScrollImmediate(rule.actionType, 1, fgHwnd, err, &startPt);
        } else {
            ok = ExecuteMouseScrollImmediate(rule.actionType, 1, fgHwnd, err, nullptr);
        }
    } else {
        ok = ExecuteHotkeyImmediate(rule.hotkey, fgHwnd, err);
    }
    if (ok) {
        ctx->lastMatched = true;
        ctx->lastDiagnosticText = L"持续滑动: " + RuleActionDisplayText(rule);
        if (ctx->config.toastEnabled) {
            const bool shouldShow = !g_hasContinuousToast ||
                                    dir != g_lastContinuousToastDir ||
                                    (nowMs >= g_lastContinuousToastMs && (nowMs - g_lastContinuousToastMs) >= 450);
            if (shouldShow) {
                const std::wstring toastText = rule.name + L"  →  " + RuleActionDisplayText(rule);
                ShowToastMessage(toastText, true, 750);
                g_hasContinuousToast = true;
                g_lastContinuousToastDir = dir;
                g_lastContinuousToastMs = nowMs;
            }
        }
    } else if (!err.empty()) {
        ctx->lastMatched = false;
        ctx->lastDiagnosticText = L"执行失败: " + err;
        if (ctx->config.toastEnabled &&
            (!g_hasContinuousToast || (nowMs >= g_lastContinuousToastMs && (nowMs - g_lastContinuousToastMs) >= 1000))) {
            ShowToastMessage(L"执行失败: " + err, false, 1400);
            g_hasContinuousToast = true;
            g_lastContinuousToastDir = dir;
            g_lastContinuousToastMs = nowMs;
        }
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

void ProcessCompletedStroke(AppContext* ctx, const CompletedStroke& stroke, HWND overrideFgHwnd, const std::wstring& overrideFgExe) {
    if (!ctx) return;

    if (ctx->globalRulesPausedByEditor) {
        NotifyEditorRawStroke(ctx, stroke, {}, 0);
        return;
    }

    if (!ctx->config.enabled) {
        return;
    }

    HWND fgHwnd = nullptr;
    std::wstring fgExe;
    ResolveTargetForeground(ctx, overrideFgHwnd, overrideFgExe, fgHwnd, fgExe);

    const bool diagVisible = (ctx->settingsHwnd && IsWindowVisible(ctx->settingsHwnd));
    const RecognitionResult res = EvaluateCompletedStroke(stroke, fgExe,
                                                          ctx->config.rules, ctx->config.minScore,
                                                          diagVisible);

    ctx->lastStroke = stroke.points;
    ctx->lastScore = res.score;
    ctx->lastMatched = res.matched;
    ctx->lastDiagnosticText = res.detectedLabel;

    if (res.matched && res.ruleIndex >= 0 && static_cast<size_t>(res.ruleIndex) < ctx->config.rules.size()) {
        const auto& rule = ctx->config.rules[static_cast<size_t>(res.ruleIndex)];
        const uint64_t nowMs = GetTickCount64();
        const uint64_t cooldownMs = (IsMouseClickAction(rule.actionType) || IsMouseScrollAction(rule.actionType))
            ? kMouseClickCooldownMs
            : kRuleCooldownMs;
        if (rule.id == g_lastTriggeredRuleId && nowMs >= g_lastTriggeredTickMs &&
            (nowMs - g_lastTriggeredTickMs) < cooldownMs) {
            LogLine(L"防抖忽略短时重复触发 [" + rule.name + L"]");
            RefreshDiagnosticCanvas(ctx);
            return;
        }
        g_lastTriggeredRuleId = rule.id;
        g_lastTriggeredTickMs = nowMs;

        POINT clickPt = {};
        const POINT* clickPtPtr = nullptr;
        const bool isMouseClick = IsMouseClickAction(rule.actionType);
        const bool isMouseScroll = IsMouseScrollAction(rule.actionType);
        const bool isMouseAct = isMouseClick || isMouseScroll;
        if (isMouseAct && !stroke.points.empty()) {
            const Point2D& targetNorm = isMouseScroll ? stroke.points.front() : stroke.points.back();
            clickPt = StrokePointToScreenPixel(targetNorm, stroke.screenAspect);
            clickPtPtr = &clickPt;
        }

        if (isMouseAct) {
            ++g_mouseClickInFlight;
            SetTriggerBarTintClickThrough(true);
        }

        std::wstring err;
        const bool ok = ExecuteAction(rule, fgHwnd, err, clickPtPtr, ctx->config.allowElevatedRunCommand);
        if (isMouseAct && !ok) {
            if (g_mouseClickInFlight > 0) --g_mouseClickInFlight;
            if (g_mouseClickInFlight == 0) {
                SetTriggerBarTintClickThrough(false);
            }
        }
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
    case WM_INPUT_DEVICE_CHANGE:
        g_ctx.hidParser.HandleDeviceChange(wParam, lParam);
        EnsureTriggerBarTopmost();
        return 0;
    case WM_INPUT: {
        const uint64_t nowMs = GetTickCount64();
        if (g_ctx.hidParser.HandleRawInput(lParam, nowMs, g_inputFramesBuf)) {
            for (const auto& frame : g_inputFramesBuf) {
                if (IsTriggerBarHubInteracting() || g_ctx.activeChannel != TriggerChannel::None) {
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
                        HandleCompletedStrokeWithTapSupport(&g_ctx, completed, nullptr, L"");
                    } else {
                        RefreshDiagnosticCanvas(&g_ctx);
                    }
                }
            }
            UpdateWatchdogTimer(hwnd);
        }
        return 0;
    }
    case WM_TIMER: {
        if (wParam == kArrowRepeatTimerId) {
            const int peakFingers = g_ctx.channelTracker.PeakFingerCount();
            if (g_ctx.activeChannel != TriggerChannel::None &&
                g_ctx.channelTracker.IsActive() &&
                (peakFingers == 1 || peakFingers == 2)) {
                const auto masks = CollectContinuousDirectionMasks(
                    g_ctx.config.rules, g_ctx.activeChannel, peakFingers, g_ctx.lastRealFgExe);
                if (masks.allowedMask != 0) {
                    const ContinuousArrowEvent ev = g_ctx.arrowController.OnTick(
                        GetTickCount64(), masks.allowedMask, masks.singleDirOnlyMask);
                    if (ev.engaged) {
                        g_ctx.arrowModeSuppressesRelease = true;
                    }
                    if (ev.fireNow) {
                        HWND fgHwnd = nullptr;
                        std::wstring fgExe;
                        ResolveTargetForeground(&g_ctx, g_ctx.lastRealFgHwnd, g_ctx.lastRealFgExe, fgHwnd, fgExe);
                        DispatchContinuousArrowStep(&g_ctx, g_ctx.activeChannel, peakFingers,
                                                    ev.direction, fgHwnd, fgExe);
                    }
                }
            }
            return 0;
        }
        if (wParam == kTapFlushTimerId) {
            CompletedStroke resolvedTap;
            if (g_ctx.tapDisambiguator.PollTimeout(GetTickCount64(), resolvedTap)) {
                KillTimer(hwnd, kTapFlushTimerId);
                ProcessCompletedStroke(&g_ctx, resolvedTap, g_pendingTapFgHwnd, g_pendingTapFgExe);
            } else if (!g_ctx.tapDisambiguator.HasPending()) {
                KillTimer(hwnd, kTapFlushTimerId);
            }
            return 0;
        }
        if (wParam == kWatchdogTimerId) {
            const uint64_t nowMs = GetTickCount64();
            if (g_ctx.activeChannel != TriggerChannel::None && !IsTriggerBarColorHoldAlive()) {
                CancelTriggerBarColorHold();
                OnTriggerBarChannelHoldEnd();
                LogLine(L"悬浮条通道触点已释放（看门狗兜底）");
            }
            CompletedStroke completed;
            if (g_ctx.tracker.OnTimeout(nowMs, completed)) {
                g_ctx.liveContacts.clear();
                g_ctx.liveCentroid.clear();
                HandleCompletedStrokeWithTapSupport(&g_ctx, completed, nullptr, L"");
            }
            UpdateWatchdogTimer(hwnd);
        }
        return 0;
    }
    case WM_DISPLAYCHANGE:
        EnsureTriggerBarTopmost();
        return 0;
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
    case WM_TK_RESTORE_TINT_HITTEST: {
        if (g_mouseClickInFlight > 0) {
            --g_mouseClickInFlight;
        }
        if (g_mouseClickInFlight == 0) {
            SetTriggerBarTintClickThrough(false);
        }
        return 0;
    }
    case WM_TK_ASYNC_ERROR: {
        auto* msgPtr = reinterpret_cast<std::wstring*>(lParam);
        if (msgPtr) {
            if (g_ctx.config.toastEnabled) {
                ShowToastMessage(L"执行失败: " + *msgPtr, false, 1600);
            }
            g_ctx.lastMatched = false;
            g_ctx.lastDiagnosticText = L"执行失败: " + *msgPtr;
            RefreshDiagnosticCanvas(&g_ctx);
            delete msgPtr;
        }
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
                ShowToastMessage(L"悬浮条已隐藏（可在托盘菜单或设置中重新开启）", true, 1600);
            }
            SaveConfig(g_ctx.config);
            ApplyTriggerBarConfig(g_ctx.config);
            RefreshSettingsControls(&g_ctx);
            return 0;
        case IDM_TOGGLE_BAR_COLLAPSE:
            g_ctx.config.triggerBarCollapsed = !g_ctx.config.triggerBarCollapsed;
            if (g_ctx.config.triggerBarCollapsed) {
                ReleaseActiveTriggerChannel();
            }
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
        if (g_fgEventHook) {
            UnhookWinEvent(g_fgEventHook);
            g_fgEventHook = nullptr;
        }
        KillTimer(hwnd, kWatchdogTimerId);
        g_watchdogRunning = false;
        KillTimer(hwnd, kArrowRepeatTimerId);
        KillTimer(hwnd, kTapFlushTimerId);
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

std::wstring BuildCurrentUserMutexSddl() {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) {
        return {};
    }
    ScopedHandle token(rawToken);
    DWORD needed = 0;
    GetTokenInformation(token.Get(), TokenUser, nullptr, 0, &needed);
    if (needed == 0) {
        return {};
    }
    std::vector<BYTE> buf(needed);
    if (!GetTokenInformation(token.Get(), TokenUser, buf.data(), needed, &needed)) {
        return {};
    }
    const auto* user = reinterpret_cast<const TOKEN_USER*>(buf.data());
    LPWSTR sidStr = nullptr;
    if (!ConvertSidToStringSidW(user->User.Sid, &sidStr) || !sidStr) {
        return {};
    }
    // SYNCHRONIZE | READ_CONTROL | MUTEX_MODIFY_STATE (0x00120001) scoped solely to current user SID.
    std::wstring sddl = L"D:(A;;0x00120001;;;" + std::wstring(sidStr) + L")";
    LocalFree(sidStr);
    return sddl;
}

HANDLE AcquireSingleInstanceMutex(bool& outAlreadyRunning) {
    outAlreadyRunning = false;

    SECURITY_ATTRIBUTES sa = {};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = FALSE;
    PSECURITY_DESCRIPTOR sd = nullptr;
    SECURITY_ATTRIBUTES* saPtr = nullptr;

    std::wstring sddl = BuildCurrentUserMutexSddl();
    if (sddl.empty()) {
        sddl = L"D:(A;;0x00120001;;;OW)";
    }
    if (ConvertStringSecurityDescriptorToSecurityDescriptorW(
            sddl.c_str(), SDDL_REVISION_1, &sd, nullptr) && sd) {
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

    InitActionExecutor();

    g_ctx.hInstance = hInstance;
    g_ctx.isElevated = IsProcessElevated();
    g_ctx.onConfigChanged = OnConfigChanged;
    g_ctx.onRequestExit = OnRequestExit;
    g_ctx.onShowToast = OnShowToast;
    g_ctx.channelTracker.SetAllowSingleFingerAnywhere(true);

    const std::wstring cfgPath = GetConfigFilePath();
    std::wstring loadErr;
    const ConfigLoadStatus loadStatus = LoadConfigEx(g_ctx.config, cfgPath, loadErr);
    if (loadStatus == ConfigLoadStatus::NotFound) {
        PopulateFirstRunDefaultRules(g_ctx.config);
        SaveConfig(g_ctx.config, cfgPath);
        LogLine(L"首次运行：已写入 " + std::to_wstring(g_ctx.config.rules.size()) + L" 条默认常用手势规则");
    } else if (loadStatus == ConfigLoadStatus::ParseError || loadStatus == ConfigLoadStatus::ReadError) {
        const std::wstring bakPath = BackupCorruptConfigFile(cfgPath);
        std::wstring msg = L"读取配置文件失败：\n" + loadErr + L"\n\n";
        if (!bakPath.empty()) {
            msg += L"已自动备份原文件至：\n" + bakPath + L"\n\n";
        }
        msg += L"是否载入 18 条默认常用手势规则并覆盖当前配置？\n（选择“否”将保持空白规则且暂不覆盖原文件）";
        const int ans = MessageBoxW(nullptr, msg.c_str(), L"TouchKey 配置文件异常",
                                    MB_YESNO | MB_ICONWARNING);
        if (ans == IDYES) {
            g_ctx.config = {};
            PopulateFirstRunDefaultRules(g_ctx.config);
            SaveConfig(g_ctx.config, cfgPath);
        }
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

    HWND hostHwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW,
        kHostWindowClass,
        L"TouchKeyHost",
        WS_POPUP,
        0, 0, 0, 0,
        nullptr, nullptr, hInstance, nullptr);
    if (!hostHwnd) {
        LogLine(L"创建宿主窗口失败");
        ShutdownActionExecutor();
        Gdiplus::GdiplusShutdown(gdiToken);
        CloseHandle(mutex);
        return 1;
    }
    g_ctx.hostHwnd = hostHwnd;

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
    tbCb.onChannelHoldStart = OnTriggerBarChannelHoldStart;
    tbCb.onChannelHoldMove = OnTriggerBarChannelHoldMove;
    tbCb.onChannelHoldEnd = OnTriggerBarChannelHoldEnd;
    tbCb.onChannelDrawFrame = OnTriggerBarChannelDrawFrame;
    InitTriggerBar(hInstance, hostHwnd, tbCb);
    ApplyTriggerBarConfig(g_ctx.config);
    SetCheatSheetToggleHandler([]() {
        if (g_ctx.hostHwnd) {
            PostMessageW(g_ctx.hostHwnd, WM_TK_TOGGLE_CHEATSHEET, 0, 0);
        }
    });
    SetMouseClickFinishHandler([]() {
        if (g_ctx.hostHwnd) {
            PostMessageW(g_ctx.hostHwnd, WM_TK_RESTORE_TINT_HITTEST, 0, 0);
        }
    });
    SetActionAsyncErrorHandler([](const std::wstring& errText) {
        if (g_ctx.hostHwnd && IsWindow(g_ctx.hostHwnd)) {
            auto* copy = new std::wstring(errText);
            if (!PostMessageW(g_ctx.hostHwnd, WM_TK_ASYNC_ERROR, 0, reinterpret_cast<LPARAM>(copy))) {
                delete copy;
            }
        }
    });

    g_fgEventHook = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        nullptr, ForegroundWinEventProc, 0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    RefreshTrackedForeground(GetForegroundWindow());

    g_iconOn = CreateAppTrayIcon(true);
    g_iconOff = CreateAppTrayIcon(false);
    if (!InitTrayIcon(hostHwnd, WM_TK_TRAY, g_ctx.config.enabled ? g_iconOn : g_iconOff, BuildTrayTip(g_ctx))) {
        LogLine(L"初始化系统托盘图标失败");
    }

    if (!startMinimized) {
        OpenSettingsWindow(&g_ctx);
    }

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    // Join input worker before tearing down GDI+/COM/static mutexes.
    SetActionAsyncErrorHandler(nullptr);
    SetMouseClickFinishHandler(nullptr);
    SetCheatSheetToggleHandler(nullptr);
    ShutdownActionExecutor();

    if (g_iconOn) DestroyIcon(g_iconOn);
    if (g_iconOff) DestroyIcon(g_iconOff);
    Gdiplus::GdiplusShutdown(gdiToken);
    CloseHandle(mutex);
    LogLine(L"TouchKey 已退出");
    return 0;
}
