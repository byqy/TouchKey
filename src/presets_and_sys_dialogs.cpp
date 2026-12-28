#include "settings_internal.h"
#include "action_executor.h"
#include "presets.h"
#include "ui_draw.h"

#include <shellapi.h>

#include <vector>

namespace touchkey {

namespace {

enum {
    IDSG_BTN_OPEN_SETTINGS = 4001,
};

enum {
    IDPR_LV_PRESETS = 5001,
    IDPR_BTN_SEL_ALL_COLORS = 5002,
    IDPR_BTN_SEL_GREEN = 5003,
    IDPR_BTN_SEL_YELLOW = 5004,
    IDPR_BTN_SEL_RED = 5005,
    IDPR_BTN_SEL_MOUSE = 5006,
    IDPR_BTN_CLEAR = 5007,
};

HWND g_openSysDlgHwnd = nullptr;
HWND g_openPresetsDlgHwnd = nullptr;

struct SysGesturesDialogState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    bool closed = false;
};

LRESULT CALLBACK SysGesturesWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* ds = reinterpret_cast<SysGesturesDialogState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_COMMAND: {
        if (!ds || !ds->ctx) break;
        const WORD id = LOWORD(wParam);
        if (id == IDSG_BTN_OPEN_SETTINGS) {
            ShellExecuteW(hwnd, L"open", L"ms-settings:devices-touch", nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDCANCEL || id == IDOK) {
            ds->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (ds) ds->closed = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (ds) {
            ds->closed = true;
            if (ds->font) { DeleteObject(ds->font); ds->font = nullptr; }
            if (ds->fontBold) { DeleteObject(ds->fontBold); ds->fontBold = nullptr; }
        }
        if (g_openSysDlgHwnd == hwnd) {
            g_openSysDlgHwnd = nullptr;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

struct PresetsPickerState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HWND lvPresets = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    UiPalette palette;
    bool addedAny = false;
    bool closed = false;
};

void SetPresetChecksByFilter(PresetsPickerState* ps,
                             bool green,
                             bool yellow,
                             bool red,
                             bool mouseOnly) {
    if (!ps || !ps->lvPresets) return;
    const auto& catalog = GetCommonPresetCatalog();
    for (size_t i = 0; i < catalog.size(); ++i) {
        const auto& r = catalog[i].rule;
        const bool isMouse = IsMouseClickAction(r.actionType) || IsMouseScrollAction(r.actionType);
        if (!green && !yellow && !red && !mouseOnly) {
            ListView_SetCheckState(ps->lvPresets, static_cast<int>(i), FALSE);
        } else if (mouseOnly) {
            if (isMouse) {
                ListView_SetCheckState(ps->lvPresets, static_cast<int>(i), TRUE);
            }
        } else if (!isMouse &&
                   ((green && r.triggerChannel == TriggerChannel::Green) ||
                    (yellow && r.triggerChannel == TriggerChannel::Yellow) ||
                    (red && r.triggerChannel == TriggerChannel::Red))) {
            ListView_SetCheckState(ps->lvPresets, static_cast<int>(i), TRUE);
        }
    }
}

LRESULT CALLBACK PresetsPickerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* ps = reinterpret_cast<PresetsPickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_COMMAND: {
        if (!ps || !ps->ctx) break;
        const WORD id = LOWORD(wParam);
        if (id == IDPR_BTN_SEL_ALL_COLORS) {
            SetPresetChecksByFilter(ps, true, true, true, false);
            return 0;
        }
        if (id == IDPR_BTN_SEL_GREEN) {
            SetPresetChecksByFilter(ps, true, false, false, false);
            return 0;
        }
        if (id == IDPR_BTN_SEL_YELLOW) {
            SetPresetChecksByFilter(ps, false, true, false, false);
            return 0;
        }
        if (id == IDPR_BTN_SEL_RED) {
            SetPresetChecksByFilter(ps, false, false, true, false);
            return 0;
        }
        if (id == IDPR_BTN_SEL_MOUSE) {
            SetPresetChecksByFilter(ps, false, false, false, true);
            return 0;
        }
        if (id == IDPR_BTN_CLEAR) {
            SetPresetChecksByFilter(ps, false, false, false, false);
            return 0;
        }
        if (id == IDOK) {
            const auto& catalog = GetCommonPresetCatalog();
            std::vector<size_t> indices;
            for (size_t i = 0; i < catalog.size(); ++i) {
                if (ListView_GetCheckState(ps->lvPresets, static_cast<int>(i))) {
                    indices.push_back(i);
                }
            }
            if (indices.empty()) {
                MessageBoxW(hwnd, L"请至少勾选一条要添加的常用手势规则。", L"TouchKey", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            size_t conflictCount = 0;
            for (size_t idx : indices) {
                if (idx < catalog.size() && HasSameGestureAndScope(ps->ctx->config, catalog[idx].rule)) {
                    ++conflictCount;
                }
            }
            bool replaceConflicts = false;
            if (conflictCount > 0) {
                const std::wstring prompt =
                    L"所选规则中有 " + std::to_wstring(conflictCount) +
                    L" 条与现有手势（相同指法与生效范围）冲突。\n\n"
                    L"• 是：覆盖替换现有冲突规则\n"
                    L"• 否：跳过冲突规则，仅添加新规则\n"
                    L"• 取消：返回继续调整勾选";
                const int ans = MessageBoxW(hwnd, prompt.c_str(), L"检测到手势冲突",
                                            MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON1);
                if (ans == IDCANCEL) {
                    return 0;
                }
                replaceConflicts = (ans == IDYES);
            }
            size_t skipped = 0;
            const size_t added = AddSelectedPresets(ps->ctx->config, indices, skipped, replaceConflicts);
            if (added > 0) {
                SaveConfig(ps->ctx->config);
                ps->addedAny = true;
            }
            std::wstring summary = L"已添加 " + std::to_wstring(added) + L" 条规则";
            if (replaceConflicts && conflictCount > 0) {
                summary += L"（含覆盖 " + std::to_wstring(conflictCount) + L" 条冲突规则）。";
            } else if (skipped > 0) {
                summary += L"，跳过 " + std::to_wstring(skipped) + L" 条已有相同手势。";
            } else {
                summary += L"。";
            }
            MessageBoxW(hwnd, summary.c_str(), L"常用手势包", MB_OK | MB_ICONINFORMATION);
            ps->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDCANCEL) {
            ps->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_NOTIFY: {
        const auto* hdr = reinterpret_cast<const NMHDR*>(lParam);
        if (hdr->idFrom == IDPR_LV_PRESETS && hdr->code == NM_CUSTOMDRAW && ps) {
            auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                return CDRF_NOTIFYITEMDRAW;
            }
            const auto& catalog = GetCommonPresetCatalog();
            const size_t idx = static_cast<size_t>(cd->nmcd.dwItemSpec);
            if (idx < catalog.size()) {
                return ApplyChannelRowCustomDraw(cd, catalog[idx].rule.triggerChannel, ps->palette.dark);
            }
            return CDRF_DODEFAULT;
        }
        break;
    }
    case WM_CLOSE:
        if (ps) ps->closed = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (ps) {
            ps->closed = true;
            if (ps->font) { DeleteObject(ps->font); ps->font = nullptr; }
            if (ps->fontBold) { DeleteObject(ps->fontBold); ps->fontBold = nullptr; }
        }
        if (g_openPresetsDlgHwnd == hwnd) {
            g_openPresetsDlgHwnd = nullptr;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

void OpenSystemGesturesDialog(AppContext* ctx, HWND parentHwnd) {
    if (!ctx) return;
    if (g_openSysDlgHwnd && IsWindow(g_openSysDlgHwnd)) {
        ShowWindow(g_openSysDlgHwnd, SW_RESTORE);
        SetForegroundWindow(g_openSysDlgHwnd);
        return;
    }

    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SysGesturesWndProc;
        wc.hInstance = ctx->hInstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = kSysGesturesClass;
        RegisterClassExW(&wc);
        reg = true;
    }

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForMonitorRect(GetTouchMonitorRect());
    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(600);
    const int winH = S(260);

    RECT pr = {};
    if (parentHwnd) GetWindowRect(parentHwnd, &pr);
    const RECT monRc = GetTouchMonitorRect();
    const int posX = parentHwnd ? pr.left + ((pr.right - pr.left) - winW) / 2
                                : monRc.left + ((monRc.right - monRc.left) - winW) / 2;
    const int posY = parentHwnd ? pr.top + ((pr.bottom - pr.top) - winH) / 2
                                : monRc.top + ((monRc.bottom - monRc.top) - winH) / 2;

    SysGesturesDialogState ds;
    ds.ctx = ctx;
    ds.font = CreateUiFont(dpi, 10, FW_NORMAL);
    ds.fontBold = CreateUiFont(dpi, 10, FW_SEMIBOLD);

    HWND hwnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kSysGesturesClass,
        L"系统手势提示",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        posX, posY, winW, winH,
        parentHwnd, nullptr, ctx->hInstance, nullptr);
    if (!hwnd) {
        DeleteObject(ds.font);
        DeleteObject(ds.fontBold);
        return;
    }
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ds));
    ds.hwnd = hwnd;
    g_openSysDlgHwnd = hwnd;

    RECT cli = {};
    GetClientRect(hwnd, &cli);
    const int cw = cli.right - cli.left;
    const int ch = cli.bottom - cli.top;
    const int mx = S(22);
    int y = S(20);

    HWND lblTitle = CreateWindowExW(0, L"STATIC",
                                    L"关于 Windows 系统触控手势与防冲突说明：",
                                    WS_CHILD | WS_VISIBLE,
                                    mx, y, cw - mx * 2, S(28), hwnd, nullptr, ctx->hInstance, nullptr);
    ApplyFont(lblTitle, ds.fontBold);
    y += S(34);

    HWND lblGuide = CreateWindowExW(
        0, L"STATIC",
        L"• 颜色通道 + 1 指手势：按住悬浮条绿/黄/红键 + 另一手单指绘制仅占 2 个触点，"
        L"不会触发 Windows 系统 3/4 指手势，开箱即用无需修改系统设置。\n\n"
        L"• 颜色通道 + 2 指手势（共 3 触点）及免按 3/4 指手势：为避免与系统自带三/四指手势冲突，"
        L"请点击下方「打开 Windows 触控设置」，手动关闭「三指和四指触控手势」。",
        WS_CHILD | WS_VISIBLE,
        mx, y, cw - mx * 2, S(104), hwnd, nullptr, ctx->hInstance, nullptr);
    ApplyFont(lblGuide, ds.font);

    HWND btnWinSettings = CreateWindowExW(0, L"BUTTON", L"打开 Windows 触控设置",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                          mx, ch - S(52), S(200), S(38), hwnd,
                                          reinterpret_cast<HMENU>(IDSG_BTN_OPEN_SETTINGS), ctx->hInstance, nullptr);
    HWND btnClose = CreateWindowExW(0, L"BUTTON", L"关闭",
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                    cw - mx - S(104), ch - S(52), S(104), S(38), hwnd,
                                    reinterpret_cast<HMENU>(IDCANCEL), ctx->hInstance, nullptr);
    ApplyFont(btnWinSettings, ds.fontBold);
    ApplyFont(btnClose, ds.font);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (!ds.closed) {
        const BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
        if (ret == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (ret < 0) {
            break;
        }
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd && IsWindow(parentHwnd)) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }
    if (g_openSysDlgHwnd == hwnd) {
        g_openSysDlgHwnd = nullptr;
    }
}

bool OpenPresetsPickerDialog(AppContext* ctx, HWND parentHwnd, int themeMode) {
    if (!ctx) return false;
    if (g_openPresetsDlgHwnd && IsWindow(g_openPresetsDlgHwnd)) {
        ShowWindow(g_openPresetsDlgHwnd, SW_RESTORE);
        SetForegroundWindow(g_openPresetsDlgHwnd);
        return false;
    }

    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = PresetsPickerWndProc;
        wc.hInstance = ctx->hInstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = kPresetsDialogClass;
        RegisterClassExW(&wc);
        reg = true;
    }

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForMonitorRect(GetTouchMonitorRect());
    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(780);
    const int winH = S(540);

    RECT pr = {};
    if (parentHwnd) GetWindowRect(parentHwnd, &pr);
    const RECT monRc = GetTouchMonitorRect();
    const int posX = parentHwnd ? pr.left + ((pr.right - pr.left) - winW) / 2
                                : monRc.left + ((monRc.right - monRc.left) - winW) / 2;
    const int posY = parentHwnd ? pr.top + ((pr.bottom - pr.top) - winH) / 2
                                : monRc.top + ((monRc.bottom - monRc.top) - winH) / 2;

    PresetsPickerState ps;
    ps.ctx = ctx;
    ps.palette = ResolveUiPalette(themeMode);
    ps.font = CreateUiFont(dpi, 10, FW_NORMAL);
    ps.fontBold = CreateUiFont(dpi, 10, FW_SEMIBOLD);

    HWND hwnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kPresetsDialogClass,
        L"添加常用快捷键手势包",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        posX, posY, winW, winH,
        parentHwnd, nullptr, ctx->hInstance, nullptr);
    if (!hwnd) {
        DeleteObject(ps.font);
        DeleteObject(ps.fontBold);
        return false;
    }
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&ps));
    ps.hwnd = hwnd;
    g_openPresetsDlgHwnd = hwnd;

    RECT cli = {};
    GetClientRect(hwnd, &cli);
    const int cw = cli.right - cli.left;
    const int ch = cli.bottom - cli.top;
    const int mx = S(16);

    HWND lbl = CreateWindowExW(0, L"STATIC",
                               L"勾选要批量添加的常用快捷键与鼠标手势（存在相同手势时可选择覆盖或跳过）：",
                               WS_CHILD | WS_VISIBLE,
                               mx, S(14), cw - mx * 2, S(24), hwnd, nullptr, ctx->hInstance, nullptr);
    ApplyFont(lbl, ps.fontBold);

    const int qy = S(44);
    HWND bAllColors = CreateWindowExW(0, L"BUTTON", L"全选颜色通道", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                      mx, qy, S(122), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_ALL_COLORS), ctx->hInstance, nullptr);
    HWND bGreen = CreateWindowExW(0, L"BUTTON", L"勾选绿键", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  mx + S(128), qy, S(86), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_GREEN), ctx->hInstance, nullptr);
    HWND bYellow = CreateWindowExW(0, L"BUTTON", L"勾选黄键", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   mx + S(220), qy, S(86), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_YELLOW), ctx->hInstance, nullptr);
    HWND bRed = CreateWindowExW(0, L"BUTTON", L"勾选红键", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                mx + S(312), qy, S(86), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_RED), ctx->hInstance, nullptr);
    HWND bMouse = CreateWindowExW(0, L"BUTTON", L"勾选鼠标", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  mx + S(404), qy, S(86), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_MOUSE), ctx->hInstance, nullptr);
    HWND bClear = CreateWindowExW(0, L"BUTTON", L"清空勾选", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                  mx + S(498), qy, S(86), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_CLEAR), ctx->hInstance, nullptr);
    for (HWND bh : {bAllColors, bGreen, bYellow, bRed, bMouse, bClear}) {
        ApplyFont(bh, ps.font);
    }

    const int lvY = qy + S(44);
    const int lvH = ch - lvY - S(64);
    ps.lvPresets = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS,
                                   mx, lvY, cw - mx * 2, lvH,
                                   hwnd, reinterpret_cast<HMENU>(IDPR_LV_PRESETS), ctx->hInstance, nullptr);
    ApplyFont(ps.lvPresets, ps.font);
    ListView_SetExtendedListViewStyle(ps.lvPresets, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);
    if (ps.palette.dark) {
        ListView_SetBkColor(ps.lvPresets, ps.palette.listBg);
        ListView_SetTextBkColor(ps.lvPresets, ps.palette.listBg);
        ListView_SetTextColor(ps.lvPresets, ps.palette.textPrimary);
    }

    const int innerW = cw - mx * 2 - S(24);
    LVCOLUMNW col = {};
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = static_cast<int>(innerW * 0.23f);
    col.pszText = const_cast<LPWSTR>(L"分类");
    ListView_InsertColumn(ps.lvPresets, 0, &col);
    col.cx = static_cast<int>(innerW * 0.21f);
    col.pszText = const_cast<LPWSTR>(L"规则名称");
    ListView_InsertColumn(ps.lvPresets, 1, &col);
    col.cx = static_cast<int>(innerW * 0.26f);
    col.pszText = const_cast<LPWSTR>(L"指法与手势");
    ListView_InsertColumn(ps.lvPresets, 2, &col);
    col.cx = static_cast<int>(innerW * 0.30f);
    col.pszText = const_cast<LPWSTR>(L"触发动作");
    ListView_InsertColumn(ps.lvPresets, 3, &col);

    const auto& catalog = GetCommonPresetCatalog();
    for (size_t i = 0; i < catalog.size(); ++i) {
        const auto& tpl = catalog[i];
        LVITEMW item = {};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.pszText = const_cast<LPWSTR>(tpl.category);
        ListView_InsertItem(ps.lvPresets, &item);

        ListView_SetItemText(ps.lvPresets, static_cast<int>(i), 1, const_cast<LPWSTR>(tpl.rule.name.c_str()));
        const std::wstring gTxt = RuleGestureDisplayText(tpl.rule);
        ListView_SetItemText(ps.lvPresets, static_cast<int>(i), 2, const_cast<LPWSTR>(gTxt.c_str()));
        const std::wstring aTxt = RuleActionDisplayText(tpl.rule);
        ListView_SetItemText(ps.lvPresets, static_cast<int>(i), 3, const_cast<LPWSTR>(aTxt.c_str()));

        const bool exists = HasSameGestureAndScope(ctx->config, tpl.rule);
        ListView_SetCheckState(ps.lvPresets, static_cast<int>(i), (tpl.defaultChecked && !exists) ? TRUE : FALSE);
    }

    const int by = ch - S(50);
    HWND btnAdd = CreateWindowExW(0, L"BUTTON", L"添加所选规则", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                  cw - mx - S(246), by, S(132), S(38), hwnd,
                                  reinterpret_cast<HMENU>(IDOK), ctx->hInstance, nullptr);
    HWND btnCancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     cw - mx - S(104), by, S(104), S(38), hwnd,
                                     reinterpret_cast<HMENU>(IDCANCEL), ctx->hInstance, nullptr);
    ApplyFont(btnAdd, ps.fontBold);
    ApplyFont(btnCancel, ps.font);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (!ps.closed) {
        const BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
        if (ret == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (ret < 0) {
            break;
        }
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd && IsWindow(parentHwnd)) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }
    if (g_openPresetsDlgHwnd == hwnd) {
        g_openPresetsDlgHwnd = nullptr;
    }
    return ps.addedAny;
}

} // namespace touchkey
