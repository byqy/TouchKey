#pragma once

#include "config.h"
#include "gesture_recognizer.h"
#include "hid_touch.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace touchkey {

constexpr UINT WM_TK_TRAY = WM_APP + 10;
constexpr UINT WM_TK_SHOW_SETTINGS = WM_APP + 11;
constexpr UINT WM_TK_TOAST_HIDE = WM_APP + 12;
constexpr UINT WM_TK_TOGGLE_CHEATSHEET = WM_APP + 14;
constexpr UINT WM_TK_RESTORE_TINT_HITTEST = WM_APP + 15;
constexpr UINT WM_TK_ASYNC_ERROR = WM_APP + 16;

struct AppContext {
    HINSTANCE hInstance = nullptr;
    HWND hostHwnd = nullptr;
    HWND settingsHwnd = nullptr;
    HWND ruleEditorHwnd = nullptr;

    AppConfig config;
    HidTouchParser hidParser;
    MultiTouchStrokeTracker tracker;
    MultiTouchStrokeTracker channelTracker;
    ContinuousArrowController arrowController;
    TapDisambiguator tapDisambiguator;
    int arrowActiveFingers = 0;
    bool arrowModeSuppressesRelease = false;
    float holdOriginPxX = 0.0f;
    bool holdHintVisible = false;

    TriggerChannel activeChannel = TriggerChannel::None;
    uint64_t lastChannelFrameMs = 0;
    HWND lastRealFgHwnd = nullptr;
    std::wstring lastRealFgExe;

    bool isElevated = false;
    bool globalRulesPausedByEditor = false;
    bool editorAllowsChannelRecording = false;
    int editorRecordingFingers = 2;

    // Live diagnostic snapshot for Settings canvas
    std::vector<TouchContact> liveContacts;
    std::vector<Point2D> liveCentroid;
    std::vector<Point2D> lastStroke;
    std::wstring lastDiagnosticText = L"等待多指触摸...";
    float lastScore = 0.0f;
    bool lastMatched = false;

    // Callbacks provided by main.cpp
    void (*onConfigChanged)(AppContext* ctx) = nullptr;
    void (*onRequestExit)(AppContext* ctx) = nullptr;
    void (*onShowToast)(AppContext* ctx, const std::wstring& text, bool isSuccess) = nullptr;
    void (*onEditorRawStroke)(const CompletedStroke& stroke, const std::vector<Point2D>& liveCentroid, int liveCount) = nullptr;
};

} // namespace touchkey
