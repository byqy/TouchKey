#pragma once

#include "config.h"
#include "gesture_recognizer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace touchkey {

struct TriggerBarCallbacks {
    void (*onLayoutChanged)(bool collapsed, float xRatio, float yRatio) = nullptr;
    void (*onRequestQuickMenu)(int screenX, int screenY) = nullptr;
    void (*onChannelHoldStart)(TriggerChannel ch, float originScreenX) = nullptr;
    void (*onChannelHoldMove)(float dxPx) = nullptr;
    void (*onChannelHoldEnd)() = nullptr;
    void (*onChannelDrawFrame)(const TouchFrame& frame) = nullptr;
};

bool InitTriggerBar(HINSTANCE hInstance, HWND hostHwnd, const TriggerBarCallbacks& cb);
void ApplyTriggerBarConfig(const AppConfig& cfg);
void DestroyTriggerBar();

bool IsTriggerBarHubInteracting();
void EnsureTriggerBarTopmost();
bool IsTriggerBarColorHoldAlive();
void CancelTriggerBarColorHold();

void SetTriggerBarActiveChannel(TriggerChannel ch,
                                const AppConfig& cfg,
                                const std::wstring& foregroundExeLower,
                                bool showHint = false);

void SetTriggerBarChannelHintVisible(bool visible,
                                     const AppConfig& cfg,
                                     const std::wstring& foregroundExeLower);

void SetTriggerBarJoystickOffset(float dxPx);

void UpdateTriggerBarLiveTrail(const std::vector<Point2D>& stroke, float screenAspect);
void ClearTriggerBarLiveTrail();
void SetTriggerBarTintClickThrough(bool clickThrough);
void SetTriggerBarTintScrollHole(int screenX, int screenY);
void ClearTriggerBarTintScrollHole();

} // namespace touchkey
