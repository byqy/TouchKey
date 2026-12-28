#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

namespace touchkey {

bool DoesAutostartValueMatchExe(const std::wstring& regValue, const std::wstring& exePath);
bool IsAutostartEnabled();
bool SetAutostartEnabled(bool enabled);

bool IsProcessElevated();
bool RestartAsAdmin(HWND ownerHwnd, const wchar_t* extraArgs = L"");

} // namespace touchkey
