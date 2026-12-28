#include "autostart.h"
#include "config.h"
#include "str_util.h"
#include "win_raii.h"

#include <shellapi.h>
#include <string>

namespace touchkey {

namespace {

constexpr wchar_t kRunKeyPath[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValueName[] = L"TouchKey";

} // namespace

bool DoesAutostartValueMatchExe(const std::wstring& regValue, const std::wstring& exePath) {
    if (regValue.empty() || exePath.empty()) {
        return false;
    }

    size_t start = 0;
    while (start < regValue.size() && (regValue[start] == L' ' || regValue[start] == L'\t')) {
        ++start;
    }
    if (start >= regValue.size()) {
        return false;
    }

    std::wstring parsedExe;
    if (regValue[start] == L'"') {
        const size_t closeQuote = regValue.find(L'"', start + 1);
        if (closeQuote == std::wstring::npos) {
            return false;
        }
        parsedExe = regValue.substr(start + 1, closeQuote - start - 1);
    } else {
        const size_t spacePos = regValue.find_first_of(L" \t", start);
        parsedExe = (spacePos == std::wstring::npos)
            ? regValue.substr(start)
            : regValue.substr(start, spacePos - start);
    }

    return ToLowerTrim(parsedExe) == ToLowerTrim(exePath);
}

bool IsAutostartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    LONG rc = RegQueryValueExW(hKey, kRunValueName, nullptr, &type, nullptr, &size);
    if (rc != ERROR_SUCCESS || type != REG_SZ || size <= sizeof(wchar_t)) {
        RegCloseKey(hKey);
        return false;
    }

    std::wstring buf(size / sizeof(wchar_t) + 1, L'\0');
    rc = RegQueryValueExW(hKey, kRunValueName, nullptr, &type,
                          reinterpret_cast<BYTE*>(buf.data()), &size);
    RegCloseKey(hKey);
    if (rc != ERROR_SUCCESS || type != REG_SZ) {
        return false;
    }
    const size_t nul = buf.find(L'\0');
    if (nul != std::wstring::npos) {
        buf.resize(nul);
    }
    return DoesAutostartValueMatchExe(buf, GetExeFullPath());
}

bool SetAutostartEnabled(bool enabled) {
    HKEY hKey = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRunKeyPath, 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &hKey, nullptr) != ERROR_SUCCESS) {
        return false;
    }

    LONG rc = ERROR_SUCCESS;
    if (enabled) {
        const std::wstring cmd = L"\"" + GetExeFullPath() + L"\" --minimized";
        rc = RegSetValueExW(hKey, kRunValueName, 0, REG_SZ,
                            reinterpret_cast<const BYTE*>(cmd.c_str()),
                            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        rc = RegDeleteValueW(hKey, kRunValueName);
        if (rc == ERROR_FILE_NOT_FOUND) {
            rc = ERROR_SUCCESS;
        }
    }

    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

bool IsProcessElevated() {
    HANDLE rawToken = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &rawToken)) {
        return false;
    }
    ScopedHandle token(rawToken);
    TOKEN_ELEVATION elev = {};
    DWORD retLen = 0;
    const BOOL ok = GetTokenInformation(token.Get(), TokenElevation, &elev, sizeof(elev), &retLen);
    return ok && elev.TokenIsElevated != 0;
}

bool RestartAsAdmin(HWND ownerHwnd, const wchar_t* extraArgs) {
    const std::wstring exePath = GetExeFullPath();
    std::wstring params = L"--elevated-restart";
    if (extraArgs && extraArgs[0] != L'\0') {
        params += L" ";
        params += extraArgs;
    }
    SHELLEXECUTEINFOW sei = {};
    sei.cbSize = sizeof(sei);
    sei.hwnd = ownerHwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = exePath.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

} // namespace touchkey
