#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace touchkey {

bool IsAutostartEnabled();
bool SetAutostartEnabled(bool enabled);

bool IsProcessElevated();
bool RestartAsAdmin(HWND ownerHwnd, const wchar_t* extraArgs = L"");

} // namespace touchkey
