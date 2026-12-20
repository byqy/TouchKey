#pragma once

#include "app_state.h"

namespace touchkey {

void OpenSettingsWindow(AppContext* ctx);
void OpenSystemGesturesDialog(AppContext* ctx, HWND parentHwnd);
void RefreshSettingsControls(AppContext* ctx);
void RefreshDiagnosticCanvas(AppContext* ctx);
void NotifyEditorRawStroke(AppContext* ctx,
                           const CompletedStroke& stroke,
                           const std::vector<Point2D>& liveCentroid,
                           int liveCount);

} // namespace touchkey
