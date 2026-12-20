#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>

namespace touchkey {

HICON CreateAppTrayIcon(bool enabled);

bool InitTrayIcon(HWND ownerHwnd, UINT callbackMsg, HICON icon, const std::wstring& tip);
void UpdateTrayIcon(HWND ownerHwnd, HICON icon, const std::wstring& tip);
void RemoveTrayIcon(HWND ownerHwnd);

bool InitToastWindow(HINSTANCE hInstance);
void ShowToastMessage(const std::wstring& text, bool isSuccess, UINT durationMs = 950);
void DestroyToastWindow();

} // namespace touchkey
