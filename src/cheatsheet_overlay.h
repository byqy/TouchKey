#pragma once

#include "config.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace touchkey {

struct CheatSheetEntry {
    std::wstring gestureText;
    std::wstring nameText;
    std::wstring actionText;
    bool appSpecific = false;
};

// Pure helper (unit-testable): collects enabled rules matching foreground app (app-specific first, then global)
// and resolves the active shortcut hint for toggling the cheat-sheet overlay.
std::vector<CheatSheetEntry> CollectActiveCheatSheetEntries(
    const AppConfig& config,
    const std::wstring& foregroundExeLower,
    std::wstring& outToggleHint);

std::vector<CheatSheetEntry> CollectChannelCheatSheetEntries(
    const AppConfig& config,
    const std::wstring& foregroundExeLower,
    TriggerChannel channel);

bool InitCheatSheetOverlay(HINSTANCE hInstance);
bool IsCheatSheetOverlayVisible();
void RenderCheatSheetOverlay(const AppConfig& config, const std::wstring& foregroundExeLower);
void ToggleCheatSheetOverlay(const AppConfig& config, const std::wstring& foregroundExeLower);
void RefreshCheatSheetOverlayIfVisible(const AppConfig& config, const std::wstring& foregroundExeLower);
void DestroyCheatSheetOverlay();

} // namespace touchkey
