#include "action_executor.h"
#include "autostart.h"
#include "config.h"
#include "str_util.h"
#include "win_raii.h"

#include <dwmapi.h>
#include <exdisp.h>
#include <objbase.h>
#include <servprov.h>
#include <shellapi.h>
#include <shldisp.h>
#include <shlobj.h>
#include <uiautomation.h>

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <set>
#include <thread>

namespace touchkey {

namespace {

CheatSheetToggleFn g_cheatSheetToggleFn = nullptr;
MouseClickFinishFn g_mouseClickFinishFn = nullptr;
ActionAsyncErrorFn g_actionAsyncErrorFn = nullptr;
std::mutex g_desktopStateMutex;
std::vector<HWND> g_desktopSavedWindows;

struct QueuedInputTask {
    enum class Kind {
        Hotkey,
        MouseClick,
        MouseScroll
    };
    Kind kind = Kind::Hotkey;
    HotkeySpec hk{};
    POINT pt{};
    bool rightButton = false;
    bool doubleClick = false;
    MouseScrollSpec scrollSpec{};
};

std::mutex g_workerMutex;
std::condition_variable g_workerCv;
std::deque<QueuedInputTask> g_workerQueue;
std::thread g_workerThread;
bool g_workerRunning = false;
bool g_workerStopping = false;

void SendHotkeyWorker(HotkeySpec hk);
void SendMouseClickWorker(POINT targetPt, bool rightButton, bool doubleClick);
void SendMouseScrollWorker(POINT targetPt, MouseScrollSpec spec);

void ReportAsyncError(const std::wstring& msg) {
    LogLine(msg);
    if (g_actionAsyncErrorFn) {
        g_actionAsyncErrorFn(msg);
    }
}

void InputWorkerLoop() {
    while (true) {
        QueuedInputTask task;
        {
            std::unique_lock<std::mutex> lock(g_workerMutex);
            g_workerCv.wait(lock, []() { return g_workerStopping || !g_workerQueue.empty(); });
            if (g_workerStopping && g_workerQueue.empty()) {
                return;
            }
            if (g_workerStopping) {
                // Drain click-through restores without firing delayed input during shutdown.
                while (!g_workerQueue.empty()) {
                    const auto t = g_workerQueue.front();
                    g_workerQueue.pop_front();
                    if ((t.kind == QueuedInputTask::Kind::MouseClick ||
                         t.kind == QueuedInputTask::Kind::MouseScroll) &&
                        g_mouseClickFinishFn) {
                        g_mouseClickFinishFn();
                    }
                }
                return;
            }
            task = g_workerQueue.front();
            g_workerQueue.pop_front();
        }

        switch (task.kind) {
        case QueuedInputTask::Kind::Hotkey:
            SendHotkeyWorker(task.hk);
            break;
        case QueuedInputTask::Kind::MouseClick:
            SendMouseClickWorker(task.pt, task.rightButton, task.doubleClick);
            break;
        case QueuedInputTask::Kind::MouseScroll:
            SendMouseScrollWorker(task.pt, task.scrollSpec);
            break;
        }
    }
}

void EnqueueInputTask(const QueuedInputTask& task) {
    {
        std::lock_guard<std::mutex> lock(g_workerMutex);
        if (!g_workerRunning) {
            g_workerStopping = false;
            g_workerRunning = true;
            g_workerThread = std::thread(InputWorkerLoop);
        }
        g_workerQueue.push_back(task);
    }
    g_workerCv.notify_one();
}

void ScreenPointToAbsMouse(POINT targetPt, LONG& outAbsX, LONG& outAbsY) {
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const int vh = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
    outAbsX = std::clamp<LONG>(
        static_cast<LONG>(std::llround((static_cast<double>(targetPt.x - vx) * 65535.0) /
                                       static_cast<double>(std::max(1, vw - 1)))),
        0, 65535);
    outAbsY = std::clamp<LONG>(
        static_cast<LONG>(std::llround((static_cast<double>(targetPt.y - vy) * 65535.0) /
                                       static_cast<double>(std::max(1, vh - 1)))),
        0, 65535);
}

// ITipInvocation COM interface for reliably toggling Windows 10/11 Touch Keyboard.
const CLSID kClsidUiHostNoLaunch = {
    0x4CE576FA, 0x83DC, 0x4F88, {0x95, 0x1C, 0x9D, 0x07, 0x82, 0xB4, 0xE3, 0x76}
};
const IID kIidITipInvocation = {
    0x37C994E7, 0x432B, 0x4834, {0xA2, 0xF7, 0xDC, 0xE1, 0xF1, 0x3B, 0x83, 0x4B}
};

struct ITipInvocation : public IUnknown {
    virtual HRESULT STDMETHODCALLTYPE Toggle(HWND hwnd) = 0;
};

std::wstring GetExeLowerFromPid(DWORD pid) {
    if (pid == 0) {
        return {};
    }
    ScopedHandle hProc(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!hProc.Valid()) {
        return {};
    }
    wchar_t pathBuf[1024] = {};
    DWORD size = static_cast<DWORD>(std::size(pathBuf));
    std::wstring result;
    if (QueryFullProcessImageNameW(hProc.Get(), 0, pathBuf, &size) && size > 0) {
        std::wstring full(pathBuf, size);
        const size_t slash = full.find_last_of(L"\\/");
        result = ToLowerAscii((slash == std::wstring::npos) ? full : full.substr(slash + 1));
    }
    return result;
}

bool IsExtendedKey(uint16_t vk) {
    switch (vk) {
    case VK_LWIN:
    case VK_RWIN:
    case VK_APPS:
    case VK_INSERT:
    case VK_DELETE:
    case VK_HOME:
    case VK_END:
    case VK_PRIOR:
    case VK_NEXT:
    case VK_LEFT:
    case VK_RIGHT:
    case VK_UP:
    case VK_DOWN:
    case VK_DIVIDE:
    case VK_NUMLOCK:
    case VK_RCONTROL:
    case VK_RMENU:
    case VK_MEDIA_NEXT_TRACK:
    case VK_MEDIA_PREV_TRACK:
    case VK_MEDIA_STOP:
    case VK_MEDIA_PLAY_PAUSE:
    case VK_VOLUME_MUTE:
    case VK_VOLUME_DOWN:
    case VK_VOLUME_UP:
    case VK_BROWSER_BACK:
    case VK_BROWSER_FORWARD:
    case VK_BROWSER_REFRESH:
        return true;
    default:
        return false;
    }
}

bool IsShellWindowClass(HWND hwnd) {
    if (!hwnd) return false;
    wchar_t cls[128] = {};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) <= 0) {
        return false;
    }
    return IsShellWindowClassName(cls);
}

bool IsSwitchableAppWindow(HWND hwnd) {
    if (!hwnd || !IsWindowVisible(hwnd)) {
        return false;
    }
    if (GetWindow(hwnd, GW_OWNER) != nullptr) {
        return false;
    }
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) {
        return false;
    }
    if (IsShellWindowClass(hwnd)) {
        return false;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    if (GetWindowTextLengthW(hwnd) <= 0) {
        return false;
    }
    if (GetProcessExeLowerFromHwnd(hwnd) == L"touchkey.exe") {
        return false;
    }
    return true;
}

BOOL CALLBACK CollectSwitchableWindowsProc(HWND hwnd, LPARAM lParam) {
    if (IsSwitchableAppWindow(hwnd)) {
        auto* list = reinterpret_cast<std::vector<HWND>*>(lParam);
        list->push_back(hwnd);
    }
    return TRUE;
}

bool SwitchAppWindow(bool reverse) {
    std::vector<HWND> windows;
    EnumWindows(CollectSwitchableWindowsProc, reinterpret_cast<LPARAM>(&windows));
    if (windows.size() < 2) {
        return false;
    }
    HWND target = reverse ? windows.back() : windows[1];
    if (!target || !IsWindow(target)) {
        return false;
    }
    if (IsIconic(target)) {
        ShowWindow(target, SW_RESTORE);
    }
    AllowSetForegroundWindow(ASFW_ANY);
    SwitchToThisWindow(target, TRUE);
    SetForegroundWindow(target);
    return true;
}

bool IsDesktopMinimizableWindow(HWND hwnd) {
    if (!hwnd || !IsWindowVisible(hwnd)) {
        return false;
    }
    if (GetWindow(hwnd, GW_OWNER) != nullptr) {
        return false;
    }
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) {
        return false;
    }
    if (IsShellWindowClass(hwnd)) {
        return false;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    if (GetWindowTextLengthW(hwnd) <= 0) {
        return false;
    }
    return true;
}

BOOL CALLBACK CollectMinimizableWindowsProc(HWND hwnd, LPARAM lParam) {
    if (IsDesktopMinimizableWindow(hwnd) && !IsIconic(hwnd)) {
        auto* list = reinterpret_cast<std::vector<HWND>*>(lParam);
        list->push_back(hwnd);
    }
    return TRUE;
}

bool ExecuteToggleDesktop() {
    std::lock_guard<std::mutex> lock(g_desktopStateMutex);

    std::vector<HWND> activeWindows;
    EnumWindows(CollectMinimizableWindowsProc, reinterpret_cast<LPARAM>(&activeWindows));

    if (!activeWindows.empty()) {
        g_desktopSavedWindows = activeWindows;
        for (HWND h : activeWindows) {
            ShowWindowAsync(h, SW_MINIMIZE);
        }
        LogLine(L"显示桌面：已最小化 " + std::to_wstring(activeWindows.size()) + L" 个窗口");
        return true;
    }

    std::vector<HWND> toRestore;
    for (HWND h : g_desktopSavedWindows) {
        if (h && IsWindow(h) && IsIconic(h)) {
            toRestore.push_back(h);
        }
    }
    g_desktopSavedWindows.clear();

    if (toRestore.empty()) {
        LogLine(L"还原桌面：没有可恢复的已保存窗口");
        return true;
    }

    for (auto it = toRestore.rbegin(); it != toRestore.rend(); ++it) {
        ShowWindowAsync(*it, SW_RESTORE);
    }
    AllowSetForegroundWindow(ASFW_ANY);
    SwitchToThisWindow(toRestore.front(), TRUE);
    SetForegroundWindow(toRestore.front());
    LogLine(L"还原桌面：已恢复 " + std::to_wstring(toRestore.size()) + L" 个窗口");
    return true;
}

bool ExecuteNativeShortcut(NativeShortcutKind kind, HWND foregroundHwnd, std::wstring& outError) {
    switch (kind) {
    case NativeShortcutKind::ToggleDesktop:
        if (!ExecuteToggleDesktop()) {
            outError = L"显示桌面失败";
            return false;
        }
        return true;
    case NativeShortcutKind::TaskView: {
        HINSTANCE res = ShellExecuteW(nullptr, L"open", L"explorer.exe",
                                      L"shell:::{3080F90E-D7AD-11D9-BD98-0000947B0257}",
                                      nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) <= 32) {
            outError = L"打开任务视图失败";
            return false;
        }
        return true;
    }
    case NativeShortcutKind::ScreenClip: {
        HINSTANCE res = ShellExecuteW(nullptr, L"open", L"ms-screenclip:",
                                      nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(res) <= 32) {
            outError = L"启动系统截图失败";
            return false;
        }
        return true;
    }
    case NativeShortcutKind::LockScreen:
        if (!LockWorkStation()) {
            outError = L"锁屏失败，错误码: " + std::to_wstring(GetLastError());
            return false;
        }
        return true;
    case NativeShortcutKind::SwitchWindowNext:
        if (!SwitchAppWindow(false)) {
            outError = L"没有可切换的其他窗口";
            return false;
        }
        return true;
    case NativeShortcutKind::SwitchWindowPrev:
        if (!SwitchAppWindow(true)) {
            outError = L"没有可切换的其他窗口";
            return false;
        }
        return true;
    case NativeShortcutKind::CloseForeground:
        if (!foregroundHwnd || !IsWindow(foregroundHwnd) || IsShellWindowClass(foregroundHwnd)) {
            outError = L"当前没有可关闭的应用窗口";
            return false;
        }
        return PostMessageW(foregroundHwnd, WM_CLOSE, 0, 0) != FALSE;
    case NativeShortcutKind::None:
        break;
    }
    return false;
}

INPUT MakeKeyInput(uint16_t vk, bool keyUp) {
    INPUT inp = {};
    inp.type = INPUT_KEYBOARD;
    inp.ki.wVk = vk;
    inp.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    DWORD flags = 0;
    if (IsExtendedKey(vk)) {
        flags |= KEYEVENTF_EXTENDEDKEY;
    }
    if (keyUp) {
        flags |= KEYEVENTF_KEYUP;
    }
    inp.ki.dwFlags = flags;
    return inp;
}

bool SendSingleKey(uint16_t vk, bool keyUp) {
    INPUT inp = MakeKeyInput(vk, keyUp);
    const UINT sent = SendInput(1, &inp, sizeof(INPUT));
    return sent == 1;
}

void SendHotkeyWorker(HotkeySpec hk) {
    // Allow Windows touch pointer-up teardown to settle before injecting keyboard events.
    Sleep(45);

    std::vector<uint16_t> mods;
    if (hk.ctrl) mods.push_back(VK_LCONTROL);
    if (hk.alt) mods.push_back(VK_LMENU);
    if (hk.shift) mods.push_back(VK_LSHIFT);
    if (hk.win) mods.push_back(VK_LWIN);

    bool ok = true;
    DWORD lastErr = 0;
    for (uint16_t m : mods) {
        if (!SendSingleKey(m, false)) {
            ok = false;
            lastErr = GetLastError();
        }
    }

    if (hk.vk != 0) {
        if (!mods.empty()) {
            Sleep(20);
        }
        if (!SendSingleKey(hk.vk, false)) {
            ok = false;
            lastErr = GetLastError();
        }
        Sleep(25);
        if (!SendSingleKey(hk.vk, true)) {
            ok = false;
            lastErr = GetLastError();
        }
        if (!mods.empty()) {
            Sleep(20);
        }
    } else {
        Sleep(25);
    }

    for (auto it = mods.rbegin(); it != mods.rend(); ++it) {
        if (!SendSingleKey(*it, true)) {
            ok = false;
            lastErr = GetLastError();
        }
    }

    if (!ok) {
        ReportAsyncError(L"SendInput 未能完整发送按键 (err=" + std::to_wstring(lastErr) +
                         L"，可能目标窗口具有更高权限，请尝试以管理员身份运行 TouchKey): " +
                         FormatHotkeyText(hk));
    }
}

void SendMouseClickWorker(POINT targetPt, bool rightButton, bool doubleClick) {
    // Allow overlay WS_EX_TRANSPARENT hit-test update and pointer-up teardown to settle.
    Sleep(14);

    LONG absX = 0;
    LONG absY = 0;
    ScreenPointToAbsMouse(targetPt, absX, absY);

    auto sendMove = [&]() {
        SetCursorPos(targetPt.x, targetPt.y);
        INPUT inp = {};
        inp.type = INPUT_MOUSE;
        inp.mi.dx = absX;
        inp.mi.dy = absY;
        inp.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        SendInput(1, &inp, sizeof(INPUT));
    };

    auto sendClick = [&](DWORD downFlag, DWORD upFlag) -> bool {
        INPUT down = {};
        down.type = INPUT_MOUSE;
        down.mi.dx = absX;
        down.mi.dy = absY;
        down.mi.dwFlags = downFlag | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;

        INPUT up = {};
        up.type = INPUT_MOUSE;
        up.mi.dx = absX;
        up.mi.dy = absY;
        up.mi.dwFlags = upFlag | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;

        const bool ok1 = (SendInput(1, &down, sizeof(INPUT)) == 1);
        Sleep(18);
        const bool ok2 = (SendInput(1, &up, sizeof(INPUT)) == 1);
        return ok1 && ok2;
    };

    const DWORD downFlag = rightButton ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    const DWORD upFlag = rightButton ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;

    sendMove();
    Sleep(8);
    bool ok = sendClick(downFlag, upFlag);
    if (doubleClick) {
        Sleep(36);
        sendMove();
        ok = sendClick(downFlag, upFlag) && ok;
    }

    if (!ok) {
        ReportAsyncError(L"SendInput 未能完整发送鼠标点击 (err=" + std::to_wstring(GetLastError()) + L")");
    }

    // Keep tint click-through briefly so target window finishes dispatching the synthetic click.
    Sleep(35);
    if (g_mouseClickFinishFn) {
        g_mouseClickFinishFn();
    }
}

bool SendMouseScrollInput(const MouseScrollSpec& spec, const POINT* targetPt) {
    if (!spec.valid || spec.delta == 0) {
        return false;
    }

    if (targetPt) {
        LONG absX = 0;
        LONG absY = 0;
        ScreenPointToAbsMouse(*targetPt, absX, absY);
        SetCursorPos(targetPt->x, targetPt->y);
        INPUT moveInp = {};
        moveInp.type = INPUT_MOUSE;
        moveInp.mi.dx = absX;
        moveInp.mi.dy = absY;
        moveInp.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        SendInput(1, &moveInp, sizeof(INPUT));
    }

    INPUT wheelInp = {};
    wheelInp.type = INPUT_MOUSE;
    wheelInp.mi.dwFlags = spec.horizontal ? MOUSEEVENTF_HWHEEL : MOUSEEVENTF_WHEEL;
    wheelInp.mi.mouseData = static_cast<DWORD>(spec.delta);
    return SendInput(1, &wheelInp, sizeof(INPUT)) == 1;
}

void SendMouseScrollWorker(POINT targetPt, MouseScrollSpec spec) {
    Sleep(14);
    if (!SendMouseScrollInput(spec, &targetPt)) {
        ReportAsyncError(L"SendInput 未能发送鼠标滚轮事件 (err=" + std::to_wstring(GetLastError()) + L")");
    }
    Sleep(35);
    if (g_mouseClickFinishFn) {
        g_mouseClickFinishFn();
    }
}

bool LaunchUnelevatedViaShell(const std::wstring& path, const std::wstring& args, std::wstring& outError) {
    ScopedComInit com(COINIT_APARTMENTTHREADED);
    if (!com.Succeeded() && com.Result() != RPC_E_CHANGED_MODE) {
        outError = L"初始化 COM 失败，无法降权启动程序";
        return false;
    }

    ComPtr<IShellWindows> shellWindows;
    HRESULT hr = CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_LOCAL_SERVER,
                                  IID_PPV_ARGS(shellWindows.Put()));
    if (FAILED(hr) || !shellWindows) {
        outError = L"无法连接桌面 Shell 执行降权启动（可在设置“更多”中开启管理员运行）";
        return false;
    }

    VARIANT vEmpty;
    VariantInit(&vEmpty);
    LONG hwndDesktop = 0;
    ComPtr<IDispatch> dispDesktop;
    hr = shellWindows->FindWindowSW(&vEmpty, &vEmpty, SWC_DESKTOP, &hwndDesktop,
                                    SWFO_NEEDDISPATCH, dispDesktop.Put());
    if (FAILED(hr) || !dispDesktop) {
        outError = L"未找到桌面 Explorer 窗口，无法降权启动程序";
        return false;
    }

    ComPtr<IServiceProvider> serviceProvider;
    hr = dispDesktop->QueryInterface(IID_PPV_ARGS(serviceProvider.Put()));
    if (FAILED(hr) || !serviceProvider) {
        outError = L"获取 Shell 服务失败，无法降权启动程序";
        return false;
    }

    ComPtr<IShellBrowser> shellBrowser;
    hr = serviceProvider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(shellBrowser.Put()));
    if (FAILED(hr) || !shellBrowser) {
        outError = L"获取 Shell 浏览器失败，无法降权启动程序";
        return false;
    }

    ComPtr<IShellView> shellView;
    hr = shellBrowser->QueryActiveShellView(shellView.Put());
    if (FAILED(hr) || !shellView) {
        outError = L"获取桌面视图失败，无法降权启动程序";
        return false;
    }

    ComPtr<IDispatch> dispView;
    hr = shellView->GetItemObject(SVGIO_BACKGROUND, IID_PPV_ARGS(dispView.Put()));
    if (FAILED(hr) || !dispView) {
        outError = L"获取桌面背景对象失败，无法降权启动程序";
        return false;
    }

    ComPtr<IShellFolderViewDual> folderView;
    hr = dispView->QueryInterface(IID_PPV_ARGS(folderView.Put()));
    if (FAILED(hr) || !folderView) {
        outError = L"获取桌面文件夹视图失败，无法降权启动程序";
        return false;
    }

    ComPtr<IDispatch> dispApp;
    hr = folderView->get_Application(dispApp.Put());
    if (FAILED(hr) || !dispApp) {
        outError = L"获取 Shell 应用对象失败，无法降权启动程序";
        return false;
    }

    ComPtr<IShellDispatch2> shellDispatch;
    hr = dispApp->QueryInterface(IID_PPV_ARGS(shellDispatch.Put()));
    if (FAILED(hr) || !shellDispatch) {
        outError = L"获取 IShellDispatch2 失败，无法降权启动程序";
        return false;
    }

    BSTR bstrFile = SysAllocString(path.c_str());
    VARIANT vArgs;
    VariantInit(&vArgs);
    if (!args.empty()) {
        vArgs.vt = VT_BSTR;
        vArgs.bstrVal = SysAllocString(args.c_str());
    }
    VARIANT vDir;
    VariantInit(&vDir);
    VARIANT vOp;
    VariantInit(&vOp);
    vOp.vt = VT_BSTR;
    vOp.bstrVal = SysAllocString(L"open");
    VARIANT vShow;
    VariantInit(&vShow);
    vShow.vt = VT_I4;
    vShow.lVal = SW_SHOWNORMAL;

    hr = bstrFile ? shellDispatch->ShellExecute(bstrFile, vArgs, vDir, vOp, vShow) : E_OUTOFMEMORY;

    if (bstrFile) SysFreeString(bstrFile);
    VariantClear(&vArgs);
    VariantClear(&vDir);
    VariantClear(&vOp);
    VariantClear(&vShow);

    if (FAILED(hr)) {
        outError = L"降权启动程序失败，HRESULT=" + std::to_wstring(static_cast<long>(hr));
        return false;
    }
    return true;
}

bool ToggleTouchKeyboardImpl(std::wstring& outError) {
    {
        ScopedComInit com(COINIT_APARTMENTTHREADED);
        ComPtr<ITipInvocation> tip;
        HRESULT hr = CoCreateInstance(kClsidUiHostNoLaunch, nullptr,
                                      CLSCTX_INPROC_HANDLER | CLSCTX_LOCAL_SERVER,
                                      kIidITipInvocation, reinterpret_cast<void**>(tip.Put()));
        if (SUCCEEDED(hr) && tip) {
            if (SUCCEEDED(tip->Toggle(GetDesktopWindow()))) {
                return true;
            }
        }
    }

    // Fallback: locate TabTip.exe dynamically via FOLDERID_ProgramFilesCommon.
    std::wstring tabTipPath = L"C:\\Program Files\\Common Files\\microsoft shared\\ink\\TabTip.exe";
    PWSTR commonFiles = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFilesCommon, 0, nullptr, &commonFiles)) && commonFiles) {
        tabTipPath = std::wstring(commonFiles) + L"\\microsoft shared\\ink\\TabTip.exe";
        CoTaskMemFree(commonFiles);
    }
    HINSTANCE res = ShellExecuteW(nullptr, L"open", tabTipPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) > 32) {
        return true;
    }
    outError = L"无法呼出系统触摸键盘";
    return false;
}

bool ContainsVirtualTouchpadKeyword(const std::wstring& lower) {
    return lower.find(L"virtual touchpad") != std::wstring::npos ||
           lower.find(L"虚拟触摸板") != std::wstring::npos ||
           lower.find(L"虛擬觸控板") != std::wstring::npos ||
           lower.find(L"仮想タッチパッド") != std::wstring::npos;
}

bool ContainsTouchpadKeyword(const std::wstring& lower) {
    return lower.find(L"touchpad") != std::wstring::npos ||
           lower.find(L"触摸板") != std::wstring::npos ||
           lower.find(L"觸控板") != std::wstring::npos ||
           lower.find(L"タッチパッド") != std::wstring::npos;
}

bool IsWindowStillVisiblyOpen(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
        return false;
    }
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return false;
    }
    RECT rc = {};
    if (!GetWindowRect(hwnd, &rc)) {
        return false;
    }
    if ((rc.right - rc.left) < 40 || (rc.bottom - rc.top) < 40) {
        return false;
    }
    return true;
}

bool WaitUntilWindowClosed(HWND hwnd, int maxPolls, DWORD stepMs) {
    for (int i = 0; i < maxPolls; ++i) {
        if (!IsWindowStillVisiblyOpen(hwnd)) {
            return true;
        }
        Sleep(stepMs);
    }
    return !IsWindowStillVisiblyOpen(hwnd);
}

bool TryCloseViaUIAutomation(HWND frameHwnd) {
    if (!frameHwnd || !IsWindowStillVisiblyOpen(frameHwnd)) {
        return true;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool needUninit = SUCCEEDED(hr);

    bool closed = false;
    IUIAutomation* uia = nullptr;
    IUIAutomationElement* rootElem = nullptr;
    IUIAutomationWindowPattern* winPat = nullptr;
    IUIAutomationCondition* condCloseId = nullptr;
    IUIAutomationCondition* condButton = nullptr;
    IUIAutomationCondition* condAnd = nullptr;
    IUIAutomationElement* closeBtn = nullptr;
    IUIAutomationInvokePattern* invokePat = nullptr;

    hr = CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia));
    if (SUCCEEDED(hr) && uia) {
        hr = uia->ElementFromHandle(frameHwnd, &rootElem);
    }

    // First try language-independent WindowPattern::Close().
    if (SUCCEEDED(hr) && rootElem) {
        if (SUCCEEDED(rootElem->GetCurrentPatternAs(UIA_WindowPatternId, IID_PPV_ARGS(&winPat))) && winPat) {
            if (SUCCEEDED(winPat->Close())) {
                closed = WaitUntilWindowClosed(frameHwnd, 4, 20);
            }
        }
    }

    // Second try language-independent UWP titlebar Close button (AutomationId="Close" & ControlType=Button).
    if (!closed && rootElem && uia) {
        VARIANT varClose;
        VariantInit(&varClose);
        varClose.vt = VT_BSTR;
        varClose.bstrVal = SysAllocString(L"Close");

        VARIANT varBtn;
        VariantInit(&varBtn);
        varBtn.vt = VT_I4;
        varBtn.lVal = UIA_ButtonControlTypeId;

        if (varClose.bstrVal != nullptr &&
            SUCCEEDED(uia->CreatePropertyCondition(UIA_AutomationIdPropertyId, varClose, &condCloseId)) &&
            condCloseId &&
            SUCCEEDED(uia->CreatePropertyCondition(UIA_ControlTypePropertyId, varBtn, &condButton)) &&
            condButton &&
            SUCCEEDED(uia->CreateAndCondition(condCloseId, condButton, &condAnd)) &&
            condAnd) {
            if (SUCCEEDED(rootElem->FindFirst(TreeScope_Descendants, condAnd, &closeBtn)) && closeBtn) {
                if (SUCCEEDED(closeBtn->GetCurrentPatternAs(UIA_InvokePatternId, IID_PPV_ARGS(&invokePat))) && invokePat) {
                    if (SUCCEEDED(invokePat->Invoke())) {
                        closed = WaitUntilWindowClosed(frameHwnd, 4, 20);
                    }
                }
            }
        }

        VariantClear(&varClose);
        VariantClear(&varBtn);
    }

    if (invokePat) invokePat->Release();
    if (closeBtn) closeBtn->Release();
    if (condAnd) condAnd->Release();
    if (condButton) condButton->Release();
    if (condCloseId) condCloseId->Release();
    if (winPat) winPat->Release();
    if (rootElem) rootElem->Release();
    if (uia) uia->Release();
    if (needUninit) CoUninitialize();
    return closed;
}

std::wstring GetWindowClassStr(HWND hwnd) {
    wchar_t cls[128] = {};
    const int len = GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls)));
    return (len > 0) ? std::wstring(cls, static_cast<size_t>(len)) : std::wstring();
}

std::wstring GetWindowTitleStr(HWND hwnd) {
    wchar_t titleBuf[256] = {};
    const int len = GetWindowTextW(hwnd, titleBuf, static_cast<int>(std::size(titleBuf)));
    return (len > 0) ? std::wstring(titleBuf, static_cast<size_t>(len)) : std::wstring();
}

bool ToggleVirtualTouchpadImpl(std::wstring& outError) {
    struct TouchpadMatch {
        HWND target = nullptr;
        HWND frame = nullptr;
        int score = 0;
        VirtualTouchpadWindowInfo info;
    };

    struct ChildEnumCtx {
        HWND frame = nullptr;
        VirtualTouchpadWindowInfo baseInfo;
        bool sawCoreWindow = false;
        TouchpadMatch* best = nullptr;
    };

    TouchpadMatch best;
    EnumWindows([](HWND hwnd, LPARAM lp) -> BOOL {
        auto* bestOut = reinterpret_cast<TouchpadMatch*>(lp);
        if (!IsWindowStillVisiblyOpen(hwnd)) {
            return TRUE;
        }

        VirtualTouchpadWindowInfo info;
        info.topClass = GetWindowClassStr(hwnd);
        if (info.topClass.empty()) {
            return TRUE;
        }
        info.topTitle = GetWindowTitleStr(hwnd);
        info.topExeLower = GetProcessExeLowerFromHwnd(hwnd);
        info.topIsTopMost = (GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;

        if (info.topClass == L"ApplicationFrameWindow") {
            ChildEnumCtx ctx;
            ctx.frame = hwnd;
            ctx.baseInfo = info;
            ctx.best = bestOut;

            EnumChildWindows(hwnd, [](HWND child, LPARAM clp) -> BOOL {
                auto* c = reinterpret_cast<ChildEnumCtx*>(clp);
                const std::wstring childClass = GetWindowClassStr(child);
                if (childClass != L"Windows.UI.Core.CoreWindow") {
                    return TRUE;
                }
                c->sawCoreWindow = true;

                VirtualTouchpadWindowInfo cand = c->baseInfo;
                cand.childClass = childClass;
                cand.childTitle = GetWindowTitleStr(child);
                cand.childExeLower = GetProcessExeLowerFromHwnd(child);

                const int score = ScoreVirtualTouchpadWindow(cand);
                if (score > c->best->score) {
                    c->best->target = child;
                    c->best->frame = c->frame;
                    c->best->score = score;
                    c->best->info = std::move(cand);
                }
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));

            if (!ctx.sawCoreWindow) {
                const int score = ScoreVirtualTouchpadWindow(info);
                if (score > bestOut->score) {
                    bestOut->target = hwnd;
                    bestOut->frame = hwnd;
                    bestOut->score = score;
                    bestOut->info = std::move(info);
                }
            }
        } else {
            const int score = ScoreVirtualTouchpadWindow(info);
            if (score > bestOut->score) {
                bestOut->target = hwnd;
                bestOut->frame = hwnd;
                bestOut->score = score;
                bestOut->info = std::move(info);
            }
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&best));

    if (best.score > 0 && best.target) {
        PostMessageW(best.target, WM_CLOSE, 0, 0);
        if (best.frame && best.frame != best.target) {
            PostMessageW(best.frame, WM_SYSCOMMAND, SC_CLOSE, 0);
            PostMessageW(best.frame, WM_CLOSE, 0, 0);
        }

        const wchar_t* method = L"WM_CLOSE/SC_CLOSE";
        HWND checkHwnd = best.frame ? best.frame : best.target;
        if (!WaitUntilWindowClosed(checkHwnd, 7, 20)) {
            if (TryCloseViaUIAutomation(checkHwnd)) {
                method = L"UIAutomation";
            } else {
                method = L"WM_CLOSE+UIAutomation(pending)";
            }
        }

        LogLine(L"已关闭虚拟触摸板 (score=" + std::to_wstring(best.score) +
                L", childExe=" + (best.info.childExeLower.empty() ? best.info.topExeLower : best.info.childExeLower) +
                L", method=" + std::wstring(method) + L")");
        return true;
    }

    HINSTANCE res = ShellExecuteW(nullptr, L"open", L"ms-virtualtouchpad:",
                                  nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        outError = L"呼出系统虚拟触摸板失败（请确认设备支持触控）";
        return false;
    }
    LogLine(L"已呼出虚拟触摸板 (ms-virtualtouchpad:)");
    return true;
}

BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
    if (!IsWindowVisible(hwnd)) {
        return TRUE;
    }
    if (GetWindow(hwnd, GW_OWNER) != nullptr) {
        return TRUE;
    }
    const LONG_PTR exStyle = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    if (exStyle & WS_EX_TOOLWINDOW) {
        return TRUE;
    }
    int titleLen = GetWindowTextLengthW(hwnd);
    if (titleLen <= 0) {
        return TRUE;
    }
    std::wstring exe = GetProcessExeLowerFromHwnd(hwnd);
    if (!exe.empty()) {
        auto* setPtr = reinterpret_cast<std::set<std::wstring>*>(lParam);
        setPtr->insert(exe);
    }
    return TRUE;
}

} // namespace

const std::vector<VirtualKeyOption>& GetVirtualKeyCatalog() {
    static const std::vector<VirtualKeyOption> kCatalog = {
        {0, L"（无主键 · 仅修饰键）"},
        // Letters A-Z
        {'A', L"A"}, {'B', L"B"}, {'C', L"C"}, {'D', L"D"}, {'E', L"E"}, {'F', L"F"},
        {'G', L"G"}, {'H', L"H"}, {'I', L"I"}, {'J', L"J"}, {'K', L"K"}, {'L', L"L"},
        {'M', L"M"}, {'N', L"N"}, {'O', L"O"}, {'P', L"P"}, {'Q', L"Q"}, {'R', L"R"},
        {'S', L"S"}, {'T', L"T"}, {'U', L"U"}, {'V', L"V"}, {'W', L"W"}, {'X', L"X"},
        {'Y', L"Y"}, {'Z', L"Z"},
        // Digits 0-9
        {'0', L"0"}, {'1', L"1"}, {'2', L"2"}, {'3', L"3"}, {'4', L"4"},
        {'5', L"5"}, {'6', L"6"}, {'7', L"7"}, {'8', L"8"}, {'9', L"9"},
        // Function keys
        {VK_F1, L"F1"}, {VK_F2, L"F2"}, {VK_F3, L"F3"}, {VK_F4, L"F4"},
        {VK_F5, L"F5"}, {VK_F6, L"F6"}, {VK_F7, L"F7"}, {VK_F8, L"F8"},
        {VK_F9, L"F9"}, {VK_F10, L"F10"}, {VK_F11, L"F11"}, {VK_F12, L"F12"},
        // Control & editing keys
        {VK_ESCAPE, L"Esc"},
        {VK_TAB, L"Tab"},
        {VK_RETURN, L"Enter"},
        {VK_SPACE, L"Space"},
        {VK_BACK, L"Backspace"},
        {VK_DELETE, L"Delete"},
        {VK_INSERT, L"Insert"},
        // Navigation
        {VK_UP, L"↑"},
        {VK_DOWN, L"↓"},
        {VK_LEFT, L"←"},
        {VK_RIGHT, L"→"},
        {VK_HOME, L"Home"},
        {VK_END, L"End"},
        {VK_PRIOR, L"PgUp"},
        {VK_NEXT, L"PgDn"},
        // Punctuation commonly used in shortcuts
        {VK_OEM_MINUS, L"-"},
        {VK_OEM_PLUS, L"="},
        {VK_OEM_4, L"["},
        {VK_OEM_6, L"]"},
        {VK_OEM_1, L";"},
        {VK_OEM_COMMA, L","},
        {VK_OEM_PERIOD, L"."},
        {VK_OEM_2, L"/"},
        {VK_OEM_3, L"`"},
        // Browser / navigation keys
        {VK_BROWSER_BACK, L"浏览器后退 (返回)"},
        {VK_BROWSER_FORWARD, L"浏览器前进"},
        {VK_BROWSER_REFRESH, L"浏览器刷新"},
        // Media keys
        {VK_MEDIA_PLAY_PAUSE, L"播放/暂停"},
        {VK_MEDIA_PREV_TRACK, L"上一首"},
        {VK_MEDIA_NEXT_TRACK, L"下一首"},
        {VK_VOLUME_UP, L"音量+"},
        {VK_VOLUME_DOWN, L"音量-"},
        {VK_VOLUME_MUTE, L"静音"},
        // System
        {VK_SNAPSHOT, L"PrtSc"},
    };
    return kCatalog;
}

std::wstring VirtualKeyDisplayName(uint16_t vk) {
    if (vk == 0) {
        return L"（无主键）";
    }
    for (const auto& item : GetVirtualKeyCatalog()) {
        if (item.vk == vk) {
            return item.label;
        }
    }
    wchar_t buf[32] = {};
    swprintf_s(buf, L"VK_0x%02X", vk);
    return buf;
}

std::wstring FormatHotkeyText(const HotkeySpec& hk) {
    std::wstring out;
    auto appendPart = [&](const wchar_t* part) {
        if (!out.empty()) out += L" + ";
        out += part;
    };
    if (hk.ctrl) appendPart(L"Ctrl");
    if (hk.alt) appendPart(L"Alt");
    if (hk.shift) appendPart(L"Shift");
    if (hk.win) appendPart(L"Win");
    if (hk.vk != 0) {
        const std::wstring keyName = VirtualKeyDisplayName(hk.vk);
        appendPart(keyName.c_str());
    }
    if (out.empty()) {
        return L"（未设置）";
    }
    return out;
}

std::wstring ActionTypeDisplayName(ActionType actionType) {
    switch (actionType) {
    case ActionType::Hotkey: return L"发送快捷键";
    case ActionType::CloseWindow: return L"关闭前台窗口";
    case ActionType::MinimizeWindow: return L"最小化前台窗口";
    case ActionType::ToggleMaximize: return L"最大化/还原前台窗口";
    case ActionType::ToggleTouchKeyboard: return L"呼出/收起触摸键盘";
    case ActionType::RunCommand: return L"运行程序/命令";
    case ActionType::ToggleCheatSheet: return L"显示/隐藏手势说明悬浮窗";
    case ActionType::ToggleVirtualTouchpad: return L"呼出/收起虚拟触摸板";
    case ActionType::MouseLeftClick: return L"鼠标左键单击（点击处）";
    case ActionType::MouseLeftDoubleClick: return L"鼠标左键双击（点击处）";
    case ActionType::MouseRightClick: return L"鼠标右键单击（点击处）";
    case ActionType::MouseRightDoubleClick: return L"鼠标右键双击（点击处）";
    case ActionType::MouseScrollDown: return L"鼠标向下滚动（看下方 · 对应上滑）";
    case ActionType::MouseScrollUp: return L"鼠标向上滚动（看上方 · 对应下滑）";
    case ActionType::MouseScrollRight: return L"鼠标向右滚动（看右侧 · 对应左滑）";
    case ActionType::MouseScrollLeft: return L"鼠标向左滚动（看左侧 · 对应右滑）";
    }
    return L"未知动作";
}

std::wstring RuleActionDisplayText(const GestureRule& rule) {
    switch (rule.actionType) {
    case ActionType::Hotkey:
        return FormatHotkeyText(rule.hotkey);
    case ActionType::RunCommand: {
        if (rule.commandPath.empty()) return L"运行程序（未指定）";
        const size_t pos = rule.commandPath.find_last_of(L"\\/");
        const std::wstring base = (pos == std::wstring::npos) ? rule.commandPath : rule.commandPath.substr(pos + 1);
        return L"运行 " + base;
    }
    default:
        return ActionTypeDisplayName(rule.actionType);
    }
}

std::wstring GetProcessExeLowerFromHwnd(HWND hwnd) {
    if (!hwnd) {
        return {};
    }
    DWORD topPid = 0;
    GetWindowThreadProcessId(hwnd, &topPid);
    if (topPid == 0) {
        return {};
    }

    // Penetrate UWP ApplicationFrameWindow to resolve the actual CoreWindow host process.
    const std::wstring topClass = GetWindowClassStr(hwnd);
    if (topClass == L"ApplicationFrameWindow") {
        struct UwpSearchCtx {
            DWORD topPid = 0;
            std::wstring exeLower;
        } search;
        search.topPid = topPid;

        EnumChildWindows(hwnd, [](HWND child, LPARAM lp) -> BOOL {
            auto* sc = reinterpret_cast<UwpSearchCtx*>(lp);
            DWORD childPid = 0;
            GetWindowThreadProcessId(child, &childPid);
            if (childPid != 0 && childPid != sc->topPid) {
                if (GetWindowClassStr(child) == L"Windows.UI.Core.CoreWindow") {
                    std::wstring childExe = GetExeLowerFromPid(childPid);
                    if (!childExe.empty()) {
                        sc->exeLower = std::move(childExe);
                        return FALSE;
                    }
                }
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&search));

        if (!search.exeLower.empty()) {
            return search.exeLower;
        }
    }

    return GetExeLowerFromPid(topPid);
}

std::wstring GetForegroundProcessExeLower() {
    return GetProcessExeLowerFromHwnd(GetForegroundWindow());
}

std::vector<std::wstring> EnumerateRunningUserProcesses() {
    std::set<std::wstring> names;
    EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&names));
    const std::wstring selfExe = L"touchkey.exe";
    names.erase(selfExe);
    return std::vector<std::wstring>(names.begin(), names.end());
}

NativeShortcutKind ClassifyNativeShortcut(const HotkeySpec& hk, bool isElevated) {
    if (hk.win && !hk.ctrl && !hk.alt && !hk.shift) {
        if (hk.vk == 'D') {
            return NativeShortcutKind::ToggleDesktop;
        }
        if (hk.vk == VK_TAB) {
            return isElevated ? NativeShortcutKind::None : NativeShortcutKind::TaskView;
        }
        if (hk.vk == 'L') {
            return NativeShortcutKind::LockScreen;
        }
    }
    if (hk.win && hk.shift && !hk.ctrl && !hk.alt && hk.vk == 'S') {
        return isElevated ? NativeShortcutKind::None : NativeShortcutKind::ScreenClip;
    }
    if (hk.alt && !hk.ctrl && !hk.win && hk.vk == VK_TAB) {
        return hk.shift ? NativeShortcutKind::SwitchWindowPrev : NativeShortcutKind::SwitchWindowNext;
    }
    if (hk.alt && !hk.ctrl && !hk.win && !hk.shift && hk.vk == VK_F4) {
        return NativeShortcutKind::CloseForeground;
    }
    return NativeShortcutKind::None;
}

bool IsWindowProcessElevated(HWND hwnd) {
    if (!hwnd) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0) return false;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) {
        const DWORD err = GetLastError();
        if (err == ERROR_ACCESS_DENIED && !IsProcessElevated()) {
            return true;
        }
        return false;
    }

    bool elevated = false;
    HANDLE hToken = nullptr;
    if (OpenProcessToken(hProc, TOKEN_QUERY, &hToken)) {
        TOKEN_ELEVATION elev = {};
        DWORD retLen = 0;
        if (GetTokenInformation(hToken, TokenElevation, &elev, sizeof(elev), &retLen)) {
            elevated = (elev.TokenIsElevated != 0);
        }
        CloseHandle(hToken);
    }
    CloseHandle(hProc);
    return elevated;
}

bool IsShellWindowClassName(const std::wstring& className) {
    return className == L"Progman" ||
           className == L"WorkerW" ||
           className == L"Shell_TrayWnd" ||
           className == L"Shell_SecondaryTrayWnd";
}

int ScoreVirtualTouchpadWindow(const VirtualTouchpadWindowInfo& info) {
    const std::wstring topTitleLower = ToLowerAscii(info.topTitle);
    const std::wstring childTitleLower = ToLowerAscii(info.childTitle);
    const std::wstring topExeLower = ToLowerAscii(info.topExeLower);
    const std::wstring childExeLower = ToLowerAscii(info.childExeLower);

    if (info.topClass == L"ApplicationFrameWindow") {
        if (ContainsVirtualTouchpadKeyword(topTitleLower)) {
            return 4;
        }
        if (info.childClass == L"Windows.UI.Core.CoreWindow" && childExeLower == L"shellexperiencehost.exe") {
            if (ContainsTouchpadKeyword(topTitleLower) || ContainsTouchpadKeyword(childTitleLower)) {
                return 4;
            }
            if (info.topIsTopMost) {
                return 3;
            }
            return 2;
        }
        if (ContainsTouchpadKeyword(topTitleLower) &&
            (childExeLower == L"textinputhost.exe" || childExeLower == L"shellexperiencehost.exe")) {
            return 3;
        }
        return 0;
    }

    if ((topExeLower == L"shellexperiencehost.exe" || topExeLower == L"textinputhost.exe") &&
        ContainsVirtualTouchpadKeyword(topTitleLower)) {
        return 1;
    }
    return 0;
}

void SetCheatSheetToggleHandler(CheatSheetToggleFn fn) {
    g_cheatSheetToggleFn = fn;
}

void SetMouseClickFinishHandler(MouseClickFinishFn fn) {
    g_mouseClickFinishFn = fn;
}

void SetActionAsyncErrorHandler(ActionAsyncErrorFn fn) {
    g_actionAsyncErrorFn = fn;
}

void InitActionExecutor() {
    std::lock_guard<std::mutex> lock(g_workerMutex);
    if (!g_workerRunning) {
        g_workerStopping = false;
        g_workerRunning = true;
        g_workerThread = std::thread(InputWorkerLoop);
    }
}

void ShutdownActionExecutor() {
    std::thread toJoin;
    {
        std::lock_guard<std::mutex> lock(g_workerMutex);
        if (!g_workerRunning) {
            return;
        }
        g_workerStopping = true;
        toJoin = std::move(g_workerThread);
        g_workerRunning = false;
    }
    g_workerCv.notify_all();
    if (toJoin.joinable()) {
        toJoin.join();
    }
}

bool IsMouseClickAction(ActionType actionType) {
    return actionType == ActionType::MouseLeftClick ||
           actionType == ActionType::MouseLeftDoubleClick ||
           actionType == ActionType::MouseRightClick ||
           actionType == ActionType::MouseRightDoubleClick;
}

bool IsMouseScrollAction(ActionType actionType) {
    return actionType == ActionType::MouseScrollDown ||
           actionType == ActionType::MouseScrollUp ||
           actionType == ActionType::MouseScrollRight ||
           actionType == ActionType::MouseScrollLeft;
}

MouseScrollSpec GetMouseScrollSpec(ActionType actionType, int notches) {
    const int n = std::max(1, notches);
    switch (actionType) {
    case ActionType::MouseScrollDown:
        return {true, false, -WHEEL_DELTA * n};
    case ActionType::MouseScrollUp:
        return {true, false, WHEEL_DELTA * n};
    case ActionType::MouseScrollRight:
        return {true, true, WHEEL_DELTA * n};
    case ActionType::MouseScrollLeft:
        return {true, true, -WHEEL_DELTA * n};
    default:
        return {};
    }
}

bool ExecuteMouseScrollImmediate(ActionType actionType, int notches, HWND foregroundHwnd,
                                 std::wstring& outError, const POINT* targetScreenPt) {
    outError.clear();
    const MouseScrollSpec spec = GetMouseScrollSpec(actionType, notches);
    if (!spec.valid) {
        outError = L"未知滚动方向";
        return false;
    }
    POINT pt = {};
    if (targetScreenPt) {
        pt = *targetScreenPt;
    } else if (!GetCursorPos(&pt)) {
        outError = L"无法获取滚动坐标";
        return false;
    }
    HWND underPt = WindowFromPoint(pt);
    HWND targetTop = underPt ? GetAncestor(underPt, GA_ROOT) : foregroundHwnd;
    if (!IsProcessElevated() && targetTop && IsWindowProcessElevated(targetTop)) {
        outError = L"滚动位置的目标窗口为管理员权限，请点击“以管理员重启”";
        return false;
    }
    if (!SendMouseScrollInput(spec, &pt)) {
        outError = L"SendInput 未能发送鼠标滚轮事件 (err=" + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    return true;
}

bool ExecuteHotkeyImmediate(const HotkeySpec& hk, HWND foregroundHwnd, std::wstring& outError) {
    outError.clear();
    if (!IsProcessElevated() && foregroundHwnd && IsWindowProcessElevated(foregroundHwnd)) {
        outError = L"目标窗口为管理员权限，请点击“以管理员重启”";
        return false;
    }

    std::vector<uint16_t> mods;
    if (hk.ctrl) mods.push_back(VK_LCONTROL);
    if (hk.alt) mods.push_back(VK_LMENU);
    if (hk.shift) mods.push_back(VK_LSHIFT);
    if (hk.win) mods.push_back(VK_LWIN);

    std::vector<INPUT> batch;
    batch.reserve(mods.size() * 2 + (hk.vk != 0 ? 2 : 0));
    for (uint16_t m : mods) {
        batch.push_back(MakeKeyInput(m, false));
    }
    if (hk.vk != 0) {
        batch.push_back(MakeKeyInput(hk.vk, false));
        batch.push_back(MakeKeyInput(hk.vk, true));
    }
    for (auto it = mods.rbegin(); it != mods.rend(); ++it) {
        batch.push_back(MakeKeyInput(*it, true));
    }

    if (batch.empty()) {
        return false;
    }
    const UINT sent = SendInput(static_cast<UINT>(batch.size()), batch.data(), sizeof(INPUT));
    if (sent != batch.size()) {
        outError = L"SendInput 未能完整发送按键 (err=" + std::to_wstring(GetLastError()) + L")";
        return false;
    }
    return true;
}

bool ExecuteAction(const GestureRule& rule, HWND foregroundHwnd, std::wstring& outError,
                   const POINT* clickScreenPt, bool allowElevatedRunCommand) {
    outError.clear();
    switch (rule.actionType) {
    case ActionType::Hotkey: {
        if (!rule.hotkey.ctrl && !rule.hotkey.alt && !rule.hotkey.shift && !rule.hotkey.win && rule.hotkey.vk == 0) {
            outError = L"快捷键为空";
            return false;
        }
        const bool elevated = IsProcessElevated();
        const NativeShortcutKind nativeKind = ClassifyNativeShortcut(rule.hotkey, elevated);
        if (nativeKind != NativeShortcutKind::None) {
            LogLine(L"动作通道 [NativeShell] " + FormatHotkeyText(rule.hotkey) +
                    L" (elevated=" + std::wstring(elevated ? L"true" : L"false") + L")");
            return ExecuteNativeShortcut(nativeKind, foregroundHwnd, outError);
        }
        if (!elevated && foregroundHwnd && IsWindowProcessElevated(foregroundHwnd)) {
            outError = L"目标窗口为管理员权限，请点击“以管理员重启”";
            return false;
        }
        LogLine(L"动作通道 [SendInput] " + FormatHotkeyText(rule.hotkey) +
                L" (elevated=" + std::wstring(elevated ? L"true" : L"false") + L")");
        QueuedInputTask task;
        task.kind = QueuedInputTask::Kind::Hotkey;
        task.hk = rule.hotkey;
        EnqueueInputTask(task);
        return true;
    }
    case ActionType::CloseWindow: {
        if (!foregroundHwnd || !IsWindow(foregroundHwnd) || IsShellWindowClass(foregroundHwnd)) {
            outError = L"当前没有可关闭的应用窗口";
            return false;
        }
        if (!IsProcessElevated() && IsWindowProcessElevated(foregroundHwnd)) {
            outError = L"目标窗口为管理员权限，请点击“以管理员重启”";
            return false;
        }
        return PostMessageW(foregroundHwnd, WM_CLOSE, 0, 0) != FALSE;
    }
    case ActionType::MinimizeWindow: {
        if (!foregroundHwnd || !IsWindow(foregroundHwnd) || IsShellWindowClass(foregroundHwnd)) {
            outError = L"未找到可最小化的应用窗口";
            return false;
        }
        if (!IsProcessElevated() && IsWindowProcessElevated(foregroundHwnd)) {
            outError = L"目标窗口为管理员权限，请点击“以管理员重启”";
            return false;
        }
        ShowWindowAsync(foregroundHwnd, SW_MINIMIZE);
        return true;
    }
    case ActionType::ToggleMaximize: {
        if (!foregroundHwnd || !IsWindow(foregroundHwnd) || IsShellWindowClass(foregroundHwnd)) {
            outError = L"未找到可最大化的应用窗口";
            return false;
        }
        if (!IsProcessElevated() && IsWindowProcessElevated(foregroundHwnd)) {
            outError = L"目标窗口为管理员权限，请点击“以管理员重启”";
            return false;
        }
        ShowWindowAsync(foregroundHwnd, IsZoomed(foregroundHwnd) ? SW_RESTORE : SW_MAXIMIZE);
        return true;
    }
    case ActionType::ToggleTouchKeyboard:
        return ToggleTouchKeyboardImpl(outError);
    case ActionType::ToggleVirtualTouchpad:
        return ToggleVirtualTouchpadImpl(outError);
    case ActionType::RunCommand: {
        if (rule.commandPath.empty()) {
            outError = L"未指定程序路径";
            return false;
        }
        if (IsProcessElevated() && !allowElevatedRunCommand) {
            return LaunchUnelevatedViaShell(rule.commandPath, rule.commandArgs, outError);
        }
        SHELLEXECUTEINFOW sei = {};
        sei.cbSize = sizeof(sei);
        sei.fMask = SEE_MASK_NOASYNC;
        sei.lpVerb = L"open";
        sei.lpFile = rule.commandPath.c_str();
        sei.lpParameters = rule.commandArgs.empty() ? nullptr : rule.commandArgs.c_str();
        sei.nShow = SW_SHOWNORMAL;
        if (!ShellExecuteExW(&sei)) {
            outError = L"启动程序失败，错误码: " + std::to_wstring(GetLastError());
            return false;
        }
        return true;
    }
    case ActionType::ToggleCheatSheet: {
        if (!g_cheatSheetToggleFn) {
            outError = L"悬浮窗模块未初始化";
            return false;
        }
        g_cheatSheetToggleFn();
        return true;
    }
    case ActionType::MouseLeftClick:
    case ActionType::MouseLeftDoubleClick:
    case ActionType::MouseRightClick:
    case ActionType::MouseRightDoubleClick: {
        POINT pt = {};
        if (clickScreenPt) {
            pt = *clickScreenPt;
        } else if (!GetCursorPos(&pt)) {
            outError = L"无法获取点击坐标";
            return false;
        }
        HWND underPt = WindowFromPoint(pt);
        HWND targetTop = underPt ? GetAncestor(underPt, GA_ROOT) : foregroundHwnd;
        if (!IsProcessElevated() && targetTop && IsWindowProcessElevated(targetTop)) {
            outError = L"点击位置的目标窗口为管理员权限，请点击“以管理员重启”";
            return false;
        }
        const bool rightBtn = (rule.actionType == ActionType::MouseRightClick ||
                               rule.actionType == ActionType::MouseRightDoubleClick);
        const bool dbl = (rule.actionType == ActionType::MouseLeftDoubleClick ||
                          rule.actionType == ActionType::MouseRightDoubleClick);
        LogLine(L"动作通道 [MouseClick] " + ActionTypeDisplayName(rule.actionType) +
                L" @(" + std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y) + L")");
        QueuedInputTask task;
        task.kind = QueuedInputTask::Kind::MouseClick;
        task.pt = pt;
        task.rightButton = rightBtn;
        task.doubleClick = dbl;
        EnqueueInputTask(task);
        return true;
    }
    case ActionType::MouseScrollDown:
    case ActionType::MouseScrollUp:
    case ActionType::MouseScrollRight:
    case ActionType::MouseScrollLeft: {
        POINT pt = {};
        if (clickScreenPt) {
            pt = *clickScreenPt;
        } else if (!GetCursorPos(&pt)) {
            outError = L"无法获取滚动坐标";
            return false;
        }
        HWND underPt = WindowFromPoint(pt);
        HWND targetTop = underPt ? GetAncestor(underPt, GA_ROOT) : foregroundHwnd;
        if (!IsProcessElevated() && targetTop && IsWindowProcessElevated(targetTop)) {
            outError = L"滚动位置的目标窗口为管理员权限，请点击“以管理员重启”";
            return false;
        }
        const MouseScrollSpec spec = GetMouseScrollSpec(rule.actionType, 3);
        LogLine(L"动作通道 [MouseScroll] " + ActionTypeDisplayName(rule.actionType) +
                L" @(" + std::to_wstring(pt.x) + L"," + std::to_wstring(pt.y) + L")");
        QueuedInputTask task;
        task.kind = QueuedInputTask::Kind::MouseScroll;
        task.pt = pt;
        task.scrollSpec = spec;
        EnqueueInputTask(task);
        return true;
    }
    }
    outError = L"未知动作类型";
    return false;
}

} // namespace touchkey
