#include "settings_window.h"
#include "settings_internal.h"
#include "action_executor.h"
#include "autostart.h"
#include "config.h"
#include "presets.h"
#include "tray_and_toast.h"
#include "ui_draw.h"

#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace touchkey {

namespace {

enum {
    IDM_CFG_IMPORT = 6101,
    IDM_CFG_EXPORT = 6102,
    IDM_CFG_RESTORE_DEFAULTS = 6103,
    IDM_BAR_SCALE_SMALL = 6110,
    IDM_BAR_SCALE_MED = 6111,
    IDM_BAR_SCALE_LARGE = 6112,
    IDM_BAR_ALPHA_LOW = 6120,
    IDM_BAR_ALPHA_MED = 6121,
    IDM_BAR_ALPHA_HIGH = 6122,
    IDM_BAR_AUTO_HINT = 6130,
    IDM_THEME_SYSTEM = 6140,
    IDM_THEME_LIGHT = 6141,
    IDM_THEME_DARK = 6142,
    IDM_ALLOW_ELEV_RUN = 6150,
};

SettingsUiState* g_settingsState = nullptr;

void RebuildFontsAndTheme(SettingsUiState* st, HWND hwnd) {
    if (!st || !st->ctx) return;
    st->palette = ResolveUiPalette(st->ctx->config.uiThemeMode);

    if (st->bgCardBrush) DeleteObject(st->bgCardBrush);
    st->bgCardBrush = CreateSolidBrush(st->palette.cardBg);

    if (st->font) DeleteObject(st->font);
    if (st->fontBold) DeleteObject(st->fontBold);
    if (st->fontSmall) DeleteObject(st->fontSmall);
    st->font = CreateUiFont(st->dpi, 10, FW_NORMAL);
    st->fontBold = CreateUiFont(st->dpi, 10, FW_SEMIBOLD);
    st->fontSmall = CreateUiFont(st->dpi, 9, FW_NORMAL);

    for (HWND h : {st->lblSens, st->cmbSens, st->lvRules}) {
        ApplyFont(h, st->font);
    }
    ApplyFont(st->lblRulesHint, st->fontSmall);

    if (st->lvRules) {
        if (st->rowHeightImgList) {
            ImageList_Destroy(st->rowHeightImgList);
        }
        st->rowHeightImgList = ImageList_Create(1, Dpi(st->dpi, 36), ILC_COLOR32, 1, 1);
        if (st->rowHeightImgList) {
            ListView_SetImageList(st->lvRules, st->rowHeightImgList, LVSIL_SMALL);
        }
        ApplyListViewTheme(st);
    }

    ApplyWindowThemeAttributes(hwnd, st->palette);
    InvalidateRect(hwnd, nullptr, TRUE);
    if (st->diagCanvas) InvalidateRect(st->diagCanvas, nullptr, FALSE);
    if (st->scopeTabsHwnd) InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
    for (HWND h : {st->chkEnabled, st->chkTriggerBar, st->chkToast, st->chkAutostart,
                   st->btnElevate, st->btnCheatSheet, st->btnTouchSettings, st->btnMore, st->btnExit,
                   st->btnAdd, st->btnAddMobile, st->btnEdit, st->btnDuplicate, st->btnDelete, st->btnTest}) {
        if (h) InvalidateRect(h, nullptr, FALSE);
    }
}

void CleanupSettingsState(SettingsUiState* st) {
    if (!st) return;
    if (st->ctx) st->ctx->settingsHwnd = nullptr;
    if (st->rowHeightImgList) { ImageList_Destroy(st->rowHeightImgList); st->rowHeightImgList = nullptr; }
    if (st->bgCardBrush) { DeleteObject(st->bgCardBrush); st->bgCardBrush = nullptr; }
    if (st->font) { DeleteObject(st->font); st->font = nullptr; }
    if (st->fontBold) { DeleteObject(st->fontBold); st->fontBold = nullptr; }
    if (st->fontSmall) { DeleteObject(st->fontSmall); st->fontSmall = nullptr; }
    delete st;
}

void LayoutSettingsWindow(SettingsUiState* st, HWND hwnd) {
    if (!st) return;
    RECT rc = {};
    GetClientRect(hwnd, &rc);
    const int cw = rc.right - rc.left;
    const int ch = rc.bottom - rc.top;
    auto S = [dpi = st->dpi](int v) { return Dpi(dpi, v); };

    const int mx = S(16);
    const int topY = S(14);
    const int topCardH = S(58);
    st->topCardRc = {mx, topY, cw - mx, topY + topCardH};

    const int ctlY = topY + S(11);
    const int ctlH = S(36);
    int tx = mx + S(10);

    MoveWindow(st->chkEnabled, tx, ctlY, S(106), ctlH, TRUE); tx += S(111);
    MoveWindow(st->chkTriggerBar, tx, ctlY, S(68), ctlH, TRUE); tx += S(73);
    MoveWindow(st->chkToast, tx, ctlY, S(68), ctlH, TRUE); tx += S(73);
    MoveWindow(st->chkAutostart, tx, ctlY, S(80), ctlH, TRUE); tx += S(86);

    MoveWindow(st->lblSens, tx, ctlY + S(4), S(46), S(28), TRUE); tx += S(46);
    MoveWindow(st->cmbSens, tx, ctlY + S(4), S(90), S(200), TRUE);

    const int wExit = S(52);
    const int wMore = S(66);
    const int wSys = S(76);
    const int wSheet = S(72);
    const int wElev = S(92);
    int rx = cw - mx - S(10);
    rx -= wExit; MoveWindow(st->btnExit, rx, ctlY, wExit, ctlH, TRUE);
    rx -= (S(5) + wMore); MoveWindow(st->btnMore, rx, ctlY, wMore, ctlH, TRUE);
    rx -= (S(5) + wSys); MoveWindow(st->btnTouchSettings, rx, ctlY, wSys, ctlH, TRUE);
    rx -= (S(5) + wSheet); MoveWindow(st->btnCheatSheet, rx, ctlY, wSheet, ctlH, TRUE);
    rx -= (S(5) + wElev); MoveWindow(st->btnElevate, rx, ctlY, wElev, ctlH, TRUE);

    const int bodyY = topY + topCardH + S(12);
    const int bodyH = std::max(S(200), ch - bodyY - S(14));
    const int leftW = std::max(S(500), static_cast<int>((cw - mx * 2 - S(14)) * 0.62f));
    st->leftCardRc = {mx, bodyY, mx + leftW, bodyY + bodyH};

    const int cardPad = S(12);
    const int innerX = mx + cardPad;
    const int innerW = std::max(S(260), leftW - cardPad * 2);
    const int scopeBarH = S(36);
    const int hintH = S(20);
    const int btnRowH = S(40);

    int cy = bodyY + S(10);
    MoveWindow(st->scopeTabsHwnd, innerX, cy, innerW, scopeBarH, TRUE);
    cy += scopeBarH + S(4);
    MoveWindow(st->lblRulesHint, innerX + S(2), cy, innerW - S(4), hintH, TRUE);
    cy += hintH + S(6);

    const int lvH = std::max(S(100), (bodyY + bodyH - cardPad - btnRowH - S(10)) - cy);
    MoveWindow(st->lvRules, innerX, cy, innerW, lvH, TRUE);

    const int bY = cy + lvH + S(10);
    const int bGap = S(6);
    const int bW = (innerW - bGap * 5) / 6;
    MoveWindow(st->btnAdd, innerX, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnAddMobile, innerX + (bW + bGap), bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnEdit, innerX + (bW + bGap) * 2, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnDuplicate, innerX + (bW + bGap) * 3, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnDelete, innerX + (bW + bGap) * 4, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnTest, innerX + (bW + bGap) * 5, bY, bW, btnRowH, TRUE);

    const int rightX = mx + leftW + S(14);
    const int rightW = std::max(S(220), cw - rightX - mx);
    MoveWindow(st->diagCanvas, rightX, bodyY, rightW, bodyH, TRUE);

    const int wDrag = S(42);
    const int wToggle = std::max(S(60), static_cast<int>(innerW * 0.12f));
    const int remW = std::max(S(220), innerW - wToggle - wDrag - S(22));
    const int w0 = static_cast<int>(remW * 0.29f);
    const int w1 = static_cast<int>(remW * 0.33f);
    const int w2 = std::max(S(80), remW - w0 - w1);
    ListView_SetColumnWidth(st->lvRules, 0, w0);
    ListView_SetColumnWidth(st->lvRules, 1, w1);
    ListView_SetColumnWidth(st->lvRules, 2, w2);
    ListView_SetColumnWidth(st->lvRules, 3, wToggle);
    ListView_SetColumnWidth(st->lvRules, 4, wDrag);

    InvalidateRect(hwnd, nullptr, FALSE);
    if (st->scopeTabsHwnd) {
        InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
    }
}

void SyncSensitivityCombo(SettingsUiState* st) {
    const float ms = st->ctx->config.minScore;
    int idx = 1;
    if (ms <= 0.68f) idx = 0;
    else if (ms >= 0.76f) idx = 2;
    SendMessageW(st->cmbSens, CB_SETCURSEL, idx, 0);
}

void ShowMoreOptionsMenu(SettingsUiState* st, HWND hwnd) {
    if (!st || !st->ctx || !st->btnMore) return;
    const auto& cfg = st->ctx->config;

    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_CFG_IMPORT, L"导入配置 (*.json)...");
    AppendMenuW(menu, MF_STRING, IDM_CFG_EXPORT, L"导出配置 (*.json)...");
    AppendMenuW(menu, MF_STRING, IDM_CFG_RESTORE_DEFAULTS, L"恢复默认规则（18 条）...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU scaleMenu = CreatePopupMenu();
    AppendMenuW(scaleMenu, MF_STRING | (cfg.triggerBarScale < 0.92f ? MF_CHECKED : 0),
                IDM_BAR_SCALE_SMALL, L"小 (85%)");
    AppendMenuW(scaleMenu, MF_STRING | (cfg.triggerBarScale >= 0.92f && cfg.triggerBarScale <= 1.10f ? MF_CHECKED : 0),
                IDM_BAR_SCALE_MED, L"中 (100%)");
    AppendMenuW(scaleMenu, MF_STRING | (cfg.triggerBarScale > 1.10f ? MF_CHECKED : 0),
                IDM_BAR_SCALE_LARGE, L"大 (120%)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(scaleMenu), L"悬浮条尺寸");

    HMENU alphaMenu = CreatePopupMenu();
    AppendMenuW(alphaMenu, MF_STRING | (cfg.triggerBarIdleAlpha <= 110 ? MF_CHECKED : 0),
                IDM_BAR_ALPHA_LOW, L"低透明度 (更隐蔽)");
    AppendMenuW(alphaMenu, MF_STRING | (cfg.triggerBarIdleAlpha > 110 && cfg.triggerBarIdleAlpha <= 180 ? MF_CHECKED : 0),
                IDM_BAR_ALPHA_MED, L"中透明度 (默认)");
    AppendMenuW(alphaMenu, MF_STRING | (cfg.triggerBarIdleAlpha > 180 ? MF_CHECKED : 0),
                IDM_BAR_ALPHA_HIGH, L"高透明度 (更醒目)");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(alphaMenu), L"悬浮条空闲透明度");

    AppendMenuW(menu, MF_STRING | (cfg.triggerBarAutoShowHint ? MF_CHECKED : 0),
                IDM_BAR_AUTO_HINT, L"按住颜色键时直接显示说明卡片");

    HMENU themeMenu = CreatePopupMenu();
    AppendMenuW(themeMenu, MF_STRING | (cfg.uiThemeMode == 0 ? MF_CHECKED : 0), IDM_THEME_SYSTEM, L"跟随系统");
    AppendMenuW(themeMenu, MF_STRING | (cfg.uiThemeMode == 1 ? MF_CHECKED : 0), IDM_THEME_LIGHT, L"浅色");
    AppendMenuW(themeMenu, MF_STRING | (cfg.uiThemeMode == 2 ? MF_CHECKED : 0), IDM_THEME_DARK, L"深色");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(themeMenu), L"界面主题");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (cfg.allowElevatedRunCommand ? MF_CHECKED : 0),
                IDM_ALLOW_ELEV_RUN, L"管理员模式下允许“运行程序”提权执行（不建议）");

    RECT br = {};
    GetWindowRect(st->btnMore, &br);
    TrackPopupMenu(menu, TPM_RIGHTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON,
                   br.right, br.bottom + 2, 0, hwnd, nullptr);
    DestroyMenu(menu);
}

LRESULT CALLBACK DiagCanvasProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        const int w = std::max<int>(1, rc.right - rc.left);
        const int h = std::max<int>(1, rc.bottom - rc.top);

        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

        const UINT dpi = g_settingsState ? g_settingsState->dpi : 96;
        const bool dark = g_settingsState ? g_settingsState->palette.dark : false;
        const float sc = static_cast<float>(dpi) / 96.0f;

        {
            Gdiplus::Graphics g(memDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            const COLORREF outerBg = g_settingsState ? g_settingsState->palette.windowBg : RGB(243, 246, 250);
            g.Clear(Gdiplus::Color(255, GetRValue(outerBg), GetGValue(outerBg), GetBValue(outerBg)));

            const float cardR = 10.0f * sc;
            Gdiplus::GraphicsPath cardPath;
            AddRoundedRectPath(cardPath, 0.0f, 0.0f, static_cast<float>(w) - 1.0f,
                               static_cast<float>(h) - 1.0f, cardR);

            const COLORREF cardBgRef = g_settingsState ? g_settingsState->palette.cardBg : RGB(255, 255, 255);
            Gdiplus::SolidBrush cardBg(Gdiplus::Color(255, GetRValue(cardBgRef), GetGValue(cardBgRef), GetBValue(cardBgRef)));
            g.FillPath(&cardBg, &cardPath);

            g.SetClip(&cardPath);
            Gdiplus::Pen gridPen(dark ? Gdiplus::Color(55, 148, 163, 184)
                                      : Gdiplus::Color(90, 203, 213, 225), 1.0f);
            const int step = std::max(24, static_cast<int>(36.0f * sc));
            for (int x = step; x < w; x += step) g.DrawLine(&gridPen, x, 0, x, h);
            for (int y = step; y < h; y += step) g.DrawLine(&gridPen, 0, y, w, y);
            g.ResetClip();

            const COLORREF bdrRef = g_settingsState ? g_settingsState->palette.cardBorder : RGB(226, 232, 240);
            Gdiplus::Pen borderPen(Gdiplus::Color(255, GetRValue(bdrRef), GetGValue(bdrRef), GetBValue(bdrRef)), 1.0f);
            g.DrawPath(&borderPen, &cardPath);

            if (g_settingsState && g_settingsState->ctx) {
                AppContext* ctx = g_settingsState->ctx;
                const Gdiplus::RectF padBox(12.0f * sc, 48.0f * sc,
                                            std::max(10.0f, static_cast<float>(w) - 24.0f * sc),
                                            std::max(10.0f, static_cast<float>(h) - 122.0f * sc));

                const RECT monRc = GetTouchMonitorRect();
                const float screenW = static_cast<float>(std::max<int>(1, monRc.right - monRc.left));
                const float screenH = static_cast<float>(std::max<int>(1, monRc.bottom - monRc.top));
                const float aspect = screenW / screenH;

                auto mapContactToCanvas = [&](float cx, float cy) -> Gdiplus::PointF {
                    const float nx = std::clamp(cx / aspect, 0.0f, 1.0f);
                    const float ny = std::clamp(cy, 0.0f, 1.0f);
                    return Gdiplus::PointF(padBox.X + nx * padBox.Width, padBox.Y + ny * padBox.Height);
                };

                if (ctx->lastStroke.size() >= 2) {
                    const Gdiplus::Color col = ctx->lastMatched
                        ? Gdiplus::Color(185, 16, 185, 129)
                        : Gdiplus::Color(170, 148, 163, 184);
                    DrawFittedPolyline(g, ctx->lastStroke, padBox, col, 3.0f * sc, true);
                }

                if (ctx->liveCentroid.size() >= 2) {
                    std::vector<Gdiplus::PointF> pts;
                    pts.reserve(ctx->liveCentroid.size());
                    for (const auto& p : ctx->liveCentroid) {
                        pts.push_back(mapContactToCanvas(p.x, p.y));
                    }
                    Gdiplus::Pen livePen(Gdiplus::Color(255, 59, 130, 246), 3.5f * sc);
                    livePen.SetStartCap(Gdiplus::LineCapRound);
                    livePen.SetEndCap(Gdiplus::LineCapRound);
                    livePen.SetLineJoin(Gdiplus::LineJoinRound);
                    g.DrawLines(&livePen, pts.data(), static_cast<INT>(pts.size()));
                }

                for (size_t i = 0; i < ctx->liveContacts.size(); ++i) {
                    const auto pt = mapContactToCanvas(ctx->liveContacts[i].x, ctx->liveContacts[i].y);
                    const float r = 10.0f * sc;
                    Gdiplus::SolidBrush fill(Gdiplus::Color(120, 59, 130, 246));
                    Gdiplus::Pen ring(Gdiplus::Color(255, 96, 165, 250), 2.0f * sc);
                    g.FillEllipse(&fill, pt.X - r, pt.Y - r, r * 2.0f, r * 2.0f);
                    g.DrawEllipse(&ring, pt.X - r, pt.Y - r, r * 2.0f, r * 2.0f);
                }

                Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                Gdiplus::Font titleFont(&ff, 13.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font textFont(&ff, 12.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::Font tipFont(&ff, 11.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

                const COLORREF subRef = g_settingsState->palette.surfaceSubtle;
                Gdiplus::SolidBrush hdrBg(Gdiplus::Color(255, GetRValue(subRef), GetGValue(subRef), GetBValue(subRef)));
                g.FillRectangle(&hdrBg, 1.0f, 1.0f, static_cast<float>(w - 2), 40.0f * sc);
                g.DrawLine(&borderPen, 0.0f, 41.0f * sc, static_cast<float>(w), 41.0f * sc);

                Gdiplus::SolidBrush titleBrush(dark ? Gdiplus::Color(255, 241, 245, 249)
                                                    : Gdiplus::Color(255, 15, 23, 42));
                const std::wstring hdrText = L"实时触控诊断画布   ·   当前触点: " +
                                             std::to_wstring(ctx->liveContacts.size());
                g.DrawString(hdrText.c_str(), -1, &titleFont,
                             Gdiplus::PointF(12.0f * sc, 11.0f * sc), &titleBrush);

                const float footTop = static_cast<float>(h) - 68.0f * sc;
                g.FillRectangle(&hdrBg, 1.0f, footTop, static_cast<float>(w - 2), 67.0f * sc);
                g.DrawLine(&borderPen, 0.0f, footTop, static_cast<float>(w), footTop);

                const std::wstring line1 = L"触屏状态: " + ctx->hidParser.LastDeviceSummary() +
                                           (ctx->isElevated ? L"   [管理员]" : L"   [普通权限]");
                const std::wstring line2 = L"最近识别: " + ctx->lastDiagnosticText;

                Gdiplus::SolidBrush mutedBrush(dark ? Gdiplus::Color(255, 148, 163, 184)
                                                    : Gdiplus::Color(255, 71, 85, 105));
                Gdiplus::SolidBrush statusBrush(ctx->lastMatched
                                                    ? Gdiplus::Color(255, 52, 211, 153)
                                                    : (dark ? Gdiplus::Color(255, 226, 232, 240)
                                                            : Gdiplus::Color(255, 30, 41, 59)));
                g.DrawString(line1.c_str(), -1, &tipFont,
                             Gdiplus::PointF(12.0f * sc, footTop + 8.0f * sc), &mutedBrush);
                Gdiplus::RectF line2Rect(12.0f * sc, footTop + 28.0f * sc,
                                         static_cast<float>(w) - 24.0f * sc, 34.0f * sc);
                Gdiplus::StringFormat sf;
                sf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
                g.DrawString(line2.c_str(), -1, &textFont, line2Rect, &sf, &statusBrush);

                if (ctx->lastStroke.empty() && ctx->liveCentroid.empty()) {
                    Gdiplus::StringFormat cf;
                    cf.SetAlignment(Gdiplus::StringAlignmentCenter);
                    cf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                    Gdiplus::SolidBrush hintBrush(Gdiplus::Color(255, 148, 163, 184));
                    g.DrawString(L"支持悬浮三色单/双指与 2/3/4 指手势\n在此实时显示触点、轨迹与匹配分数",
                                 -1, &textFont, padBox, &cf, &hintBrush);
                }
            }
        }

        BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
        SelectObject(memDc, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void DrawModernSettingsButton(const DRAWITEMSTRUCT* dis, SettingsUiState* st) {
    if (!dis || !st || !st->ctx) return;
    const UINT id = dis->CtlID;
    const RECT rc = dis->rcItem;
    const int w = std::max<int>(1, rc.right - rc.left);
    const int h = std::max<int>(1, rc.bottom - rc.top);
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const bool dark = st->palette.dark;
    const float sc = static_cast<float>(st->dpi) / 96.0f;

    std::wstring text = GetWindowTextStr(dis->hwndItem);
    Gdiplus::Color bgCol = dark ? Gdiplus::Color(255, 51, 65, 85) : Gdiplus::Color(255, 248, 250, 252);
    Gdiplus::Color borderCol = dark ? Gdiplus::Color(255, 71, 85, 105) : Gdiplus::Color(255, 203, 213, 225);
    Gdiplus::Color textCol = dark ? Gdiplus::Color(255, 226, 232, 240) : Gdiplus::Color(255, 30, 41, 59);
    bool boldText = false;
    bool drawStatusDot = false;
    Gdiplus::Color dotCol(255, 34, 197, 94);
    float radius = 8.0f * sc;

    if (id == IDC_CHK_ENABLED) {
        const bool on = st->ctx->config.enabled;
        text = on ? L"手势已启用" : L"手势已暂停";
        boldText = true;
        drawStatusDot = true;
        radius = static_cast<float>(h) * 0.48f;
        bgCol = on ? (pressed ? Gdiplus::Color(255, 22, 163, 74) : Gdiplus::Color(255, 16, 185, 129))
                   : (pressed ? Gdiplus::Color(255, 217, 119, 6) : Gdiplus::Color(255, 245, 158, 11));
        borderCol = bgCol;
        textCol = Gdiplus::Color(255, 255, 255, 255);
        dotCol = Gdiplus::Color(255, 255, 255, 255);
    } else if (id == IDC_CHK_TRIGGER_BAR || id == IDC_CHK_TOAST || id == IDC_CHK_AUTOSTART) {
        bool on = false;
        if (id == IDC_CHK_TRIGGER_BAR) on = st->ctx->config.triggerBarVisible;
        else if (id == IDC_CHK_TOAST) on = st->ctx->config.toastEnabled;
        else if (id == IDC_CHK_AUTOSTART) on = st->autostartCached;
        drawStatusDot = true;
        radius = static_cast<float>(h) * 0.48f;
        if (dark) {
            bgCol = on ? (pressed ? Gdiplus::Color(255, 30, 64, 175) : Gdiplus::Color(255, 30, 58, 138))
                       : (pressed ? Gdiplus::Color(255, 51, 65, 85) : Gdiplus::Color(255, 38, 50, 70));
            borderCol = on ? Gdiplus::Color(255, 96, 165, 250) : Gdiplus::Color(255, 71, 85, 105);
            textCol = on ? Gdiplus::Color(255, 219, 234, 254) : Gdiplus::Color(255, 148, 163, 184);
            dotCol = on ? Gdiplus::Color(255, 96, 165, 250) : Gdiplus::Color(255, 100, 116, 139);
        } else {
            bgCol = on ? (pressed ? Gdiplus::Color(255, 219, 234, 254) : Gdiplus::Color(255, 239, 246, 255))
                       : (pressed ? Gdiplus::Color(255, 226, 232, 240) : Gdiplus::Color(255, 241, 245, 249));
            borderCol = on ? Gdiplus::Color(255, 147, 197, 253) : Gdiplus::Color(255, 203, 213, 225);
            textCol = on ? Gdiplus::Color(255, 29, 78, 216) : Gdiplus::Color(255, 100, 116, 139);
            dotCol = on ? Gdiplus::Color(255, 37, 99, 235) : Gdiplus::Color(255, 148, 163, 184);
        }
    } else if (id == IDC_BTN_ADD) {
        boldText = true;
        bgCol = pressed ? Gdiplus::Color(255, 29, 78, 216) : Gdiplus::Color(255, 37, 99, 235);
        borderCol = bgCol;
        textCol = Gdiplus::Color(255, 255, 255, 255);
    } else if (id == IDC_BTN_ADD_MOBILE) {
        boldText = true;
        bgCol = dark ? (pressed ? Gdiplus::Color(255, 30, 64, 175) : Gdiplus::Color(255, 30, 58, 138))
                     : (pressed ? Gdiplus::Color(255, 219, 234, 254) : Gdiplus::Color(255, 239, 246, 255));
        borderCol = dark ? Gdiplus::Color(255, 96, 165, 250) : Gdiplus::Color(255, 147, 197, 253);
        textCol = dark ? Gdiplus::Color(255, 219, 234, 254) : Gdiplus::Color(255, 29, 78, 216);
    } else if (id == IDC_BTN_DELETE) {
        const bool hasChecked = (st->checkedRowCount > 0);
        if (hasChecked) {
            boldText = true;
            bgCol = pressed ? Gdiplus::Color(255, 220, 38, 38) : Gdiplus::Color(255, 239, 68, 68);
            borderCol = bgCol;
            textCol = Gdiplus::Color(255, 255, 255, 255);
        } else {
            bgCol = dark ? (pressed ? Gdiplus::Color(255, 127, 29, 29) : Gdiplus::Color(255, 69, 26, 26))
                         : (pressed ? Gdiplus::Color(255, 254, 226, 226) : Gdiplus::Color(255, 254, 242, 242));
            borderCol = dark ? Gdiplus::Color(255, 185, 28, 28) : Gdiplus::Color(255, 252, 165, 165);
            textCol = dark ? Gdiplus::Color(255, 252, 165, 165) : Gdiplus::Color(255, 185, 28, 28);
        }
    } else if (id == IDC_BTN_EXIT) {
        bgCol = dark ? (pressed ? Gdiplus::Color(255, 127, 29, 29) : Gdiplus::Color(255, 69, 26, 26))
                     : (pressed ? Gdiplus::Color(255, 254, 226, 226) : Gdiplus::Color(255, 254, 242, 242));
        borderCol = dark ? Gdiplus::Color(255, 185, 28, 28) : Gdiplus::Color(255, 252, 165, 165);
        textCol = dark ? Gdiplus::Color(255, 252, 165, 165) : Gdiplus::Color(255, 185, 28, 28);
    } else if (id == IDC_BTN_ELEVATE) {
        if (disabled || st->ctx->isElevated) {
            text = L"已获管理员";
            bgCol = dark ? Gdiplus::Color(255, 20, 62, 46) : Gdiplus::Color(255, 236, 253, 245);
            borderCol = dark ? Gdiplus::Color(255, 16, 185, 129) : Gdiplus::Color(255, 167, 243, 208);
            textCol = dark ? Gdiplus::Color(255, 134, 239, 172) : Gdiplus::Color(255, 6, 95, 70);
        } else {
            bgCol = dark ? (pressed ? Gdiplus::Color(255, 120, 53, 15) : Gdiplus::Color(255, 69, 44, 16))
                         : (pressed ? Gdiplus::Color(255, 253, 230, 138) : Gdiplus::Color(255, 255, 251, 235));
            borderCol = dark ? Gdiplus::Color(255, 217, 119, 6) : Gdiplus::Color(255, 252, 211, 77);
            textCol = dark ? Gdiplus::Color(255, 253, 224, 71) : Gdiplus::Color(255, 146, 64, 14);
        }
    } else if (pressed) {
        bgCol = dark ? Gdiplus::Color(255, 71, 85, 105) : Gdiplus::Color(255, 226, 232, 240);
    }

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        Gdiplus::Graphics g(memDc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        const COLORREF cardRef = st->palette.cardBg;
        g.Clear(Gdiplus::Color(255, GetRValue(cardRef), GetGValue(cardRef), GetBValue(cardRef)));

        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path, 0.5f, 0.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 1.5f, radius);
        Gdiplus::SolidBrush fillBr(bgCol);
        g.FillPath(&fillBr, &path);
        Gdiplus::Pen borderPen(borderCol, 1.0f);
        g.DrawPath(&borderPen, &path);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font f(&ff, 11.5f * sc, boldText ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush txtBr(textCol);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        if (drawStatusDot) {
            const float dotD = 7.0f * sc;
            Gdiplus::RectF bound;
            g.MeasureString(text.c_str(), -1, &f, Gdiplus::PointF(0, 0), &bound);
            const float gap = 4.0f * sc;
            const float total = dotD + gap + bound.Width;
            const float startX = std::max(5.0f * sc, (static_cast<float>(w) - total) * 0.5f);
            Gdiplus::SolidBrush dBr(dotCol);
            g.FillEllipse(&dBr, startX, (static_cast<float>(h) - dotD) * 0.5f, dotD, dotD);
            Gdiplus::StringFormat nearSf;
            nearSf.SetAlignment(Gdiplus::StringAlignmentNear);
            nearSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            nearSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
            g.DrawString(text.c_str(), -1, &f,
                         Gdiplus::RectF(startX + dotD + gap, 0.0f, std::max(10.0f, static_cast<float>(w) - (startX + dotD + gap)), static_cast<float>(h)),
                         &nearSf, &txtBr);
        } else {
            g.DrawString(text.c_str(), -1, &f, Gdiplus::RectF(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h)), &sf, &txtBr);
        }
    }

    BitBlt(dis->hDC, rc.left, rc.top, w, h, memDc, 0, 0, SRCCOPY);
    SelectObject(memDc, oldBmp);
    DeleteObject(memBmp);
    DeleteDC(memDc);
}

LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsUiState* st = g_settingsState;
    switch (msg) {
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = st ? st->dpi : GetDpiForMonitorRect(GetTouchMonitorRect());
        mmi->ptMinTrackSize.x = Dpi(dpi, 940);
        mmi->ptMinTrackSize.y = Dpi(dpi, 520);
        return 0;
    }
    case WM_DPICHANGED: {
        if (st) {
            const UINT newDpi = HIWORD(wParam);
            if (newDpi >= 72 && newDpi != st->dpi) {
                st->dpi = newDpi;
                RebuildFontsAndTheme(st, hwnd);
            }
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            if (suggested) {
                SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                             suggested->right - suggested->left,
                             suggested->bottom - suggested->top,
                             SWP_NOZORDER | SWP_NOACTIVATE);
            }
            LayoutSettingsWindow(st, hwnd);
        }
        return 0;
    }
    case WM_SETTINGCHANGE:
        if (st && st->ctx && st->ctx->config.uiThemeMode == 0) {
            RebuildFontsAndTheme(st, hwnd);
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        const int w = std::max<int>(1, rc.right - rc.left);
        const int h = std::max<int>(1, rc.bottom - rc.top);

        HDC memDc = CreateCompatibleDC(hdc);
        HBITMAP memBmp = CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

        {
            Gdiplus::Graphics g(memDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            const COLORREF winRef = st ? st->palette.windowBg : RGB(243, 246, 250);
            g.Clear(Gdiplus::Color(255, GetRValue(winRef), GetGValue(winRef), GetBValue(winRef)));

            if (st) {
                const float sc = static_cast<float>(st->dpi) / 96.0f;
                const COLORREF cardRef = st->palette.cardBg;
                const COLORREF bdrRef = st->palette.cardBorder;
                auto drawCard = [&](const RECT& cr) {
                    if (cr.right <= cr.left || cr.bottom <= cr.top) return;
                    Gdiplus::GraphicsPath p;
                    AddRoundedRectPath(p,
                                       static_cast<float>(cr.left), static_cast<float>(cr.top),
                                       static_cast<float>(cr.right - cr.left) - 1.0f,
                                       static_cast<float>(cr.bottom - cr.top) - 1.0f,
                                       10.0f * sc);
                    Gdiplus::SolidBrush fill(Gdiplus::Color(255, GetRValue(cardRef), GetGValue(cardRef), GetBValue(cardRef)));
                    Gdiplus::Pen border(Gdiplus::Color(255, GetRValue(bdrRef), GetGValue(bdrRef), GetBValue(bdrRef)), 1.0f);
                    g.FillPath(&fill, &p);
                    g.DrawPath(&border, &p);
                };
                drawCard(st->topCardRc);
                drawCard(st->leftCardRc);
            }
        }

        BitBlt(hdc, 0, 0, w, h, memDc, 0, 0, SRCCOPY);
        SelectObject(memDc, oldBmp);
        DeleteObject(memBmp);
        DeleteDC(memDc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        HWND ctl = reinterpret_cast<HWND>(lParam);
        SetBkMode(hdc, OPAQUE);
        SetBkColor(hdc, st ? st->palette.cardBg : RGB(255, 255, 255));
        if (st && ctl == st->lblRulesHint) {
            SetTextColor(hdc, (st->rowTouchMode == RowTouchMode::Dragging) ? st->palette.accent : st->palette.textMuted);
        } else {
            SetTextColor(hdc, st ? st->palette.textPrimary : RGB(51, 65, 85));
        }
        return reinterpret_cast<LRESULT>(st && st->bgCardBrush ? st->bgCardBrush : GetStockObject(WHITE_BRUSH));
    }
    case WM_DRAWITEM: {
        const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (dis && dis->CtlType == ODT_BUTTON && st) {
            DrawModernSettingsButton(dis, st);
            return TRUE;
        }
        break;
    }
    case WM_SIZE:
        LayoutSettingsWindow(st, hwnd);
        return 0;
    case WM_COMMAND: {
        if (!st || !st->ctx) break;
        AppContext* ctx = st->ctx;
        const WORD id = LOWORD(wParam);
        const WORD code = HIWORD(wParam);

        if (id == IDC_CHK_ENABLED) {
            ctx->config.enabled = !ctx->config.enabled;
            SaveConfig(ctx->config);
            InvalidateRect(st->chkEnabled, nullptr, FALSE);
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDC_CHK_TOAST) {
            ctx->config.toastEnabled = !ctx->config.toastEnabled;
            SaveConfig(ctx->config);
            InvalidateRect(st->chkToast, nullptr, FALSE);
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDC_CHK_AUTOSTART) {
            const bool want = !IsAutostartEnabled();
            if (!SetAutostartEnabled(want)) {
                MessageBoxW(hwnd, L"修改开机自启注册表项失败。", L"TouchKey", MB_OK | MB_ICONERROR);
            }
            st->autostartCached = IsAutostartEnabled();
            InvalidateRect(st->chkAutostart, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_CHK_TRIGGER_BAR) {
            ctx->config.triggerBarVisible = !ctx->config.triggerBarVisible;
            SaveConfig(ctx->config);
            InvalidateRect(st->chkTriggerBar, nullptr, FALSE);
            if (!ctx->config.triggerBarVisible && ctx->onShowToast) {
                ctx->onShowToast(ctx, L"悬浮条已隐藏（可在右下角托盘菜单或此处重新开启）", true);
            }
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDC_BTN_ELEVATE) {
            if (!ctx->isElevated && RestartAsAdmin(hwnd)) {
                if (ctx->onRequestExit) ctx->onRequestExit(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_CHEATSHEET) {
            if (ctx->hostHwnd) {
                PostMessageW(ctx->hostHwnd, WM_TK_TOGGLE_CHEATSHEET, 0, 0);
            }
            return 0;
        }
        if (id == IDC_BTN_MORE) {
            ShowMoreOptionsMenu(st, hwnd);
            return 0;
        }
        if (id == IDC_BTN_EXIT) {
            if (ctx->onRequestExit) {
                ctx->onRequestExit(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_TOUCH_SETTINGS) {
            OpenSystemGesturesDialog(ctx, hwnd);
            return 0;
        }
        if (id == IDM_CFG_EXPORT) {
            wchar_t fileBuf[1024] = L"touchkey-backup.json";
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"TouchKey 配置 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
            ofn.lpstrDefExt = L"json";
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
            ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
            if (GetSaveFileNameW(&ofn)) {
                if (SaveConfig(ctx->config, fileBuf)) {
                    MessageBoxW(hwnd, L"配置已成功导出。", L"导出配置", MB_OK | MB_ICONINFORMATION);
                } else {
                    MessageBoxW(hwnd, L"导出配置文件失败。", L"导出配置", MB_OK | MB_ICONERROR);
                }
            }
            return 0;
        }
        if (id == IDM_CFG_IMPORT) {
            wchar_t fileBuf[1024] = {};
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"TouchKey 配置 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0";
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                AppConfig imported;
                std::wstring err;
                if (LoadConfigEx(imported, fileBuf, err) == ConfigLoadStatus::Ok) {
                    const std::wstring prompt = L"已读取 " + std::to_wstring(imported.rules.size()) +
                                                L" 条规则。\n确定覆盖当前配置吗？";
                    if (MessageBoxW(hwnd, prompt.c_str(), L"导入配置", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                        ctx->config = std::move(imported);
                        SaveConfig(ctx->config);
                        RebuildFontsAndTheme(st, hwnd);
                        RefreshSettingsControls(ctx);
                        if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
                    }
                } else {
                    MessageBoxW(hwnd, (L"导入失败：\n" + err).c_str(), L"导入配置", MB_OK | MB_ICONERROR);
                }
            }
            return 0;
        }
        if (id == IDM_CFG_RESTORE_DEFAULTS) {
            if (MessageBoxW(hwnd, L"确定清空现有规则并恢复 18 条默认核心规则吗？",
                            L"恢复默认规则", MB_YESNO | MB_ICONWARNING) == IDYES) {
                ctx->config.rules.clear();
                ctx->config.nextRuleId = 1;
                PopulateFirstRunDefaultRules(ctx->config);
                SaveConfig(ctx->config);
                PopulateRulesList(st);
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
            return 0;
        }
        if (id == IDM_BAR_SCALE_SMALL || id == IDM_BAR_SCALE_MED || id == IDM_BAR_SCALE_LARGE) {
            ctx->config.triggerBarScale = (id == IDM_BAR_SCALE_SMALL) ? 0.85f :
                                          ((id == IDM_BAR_SCALE_LARGE) ? 1.20f : 1.00f);
            SaveConfig(ctx->config);
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDM_BAR_ALPHA_LOW || id == IDM_BAR_ALPHA_MED || id == IDM_BAR_ALPHA_HIGH) {
            ctx->config.triggerBarIdleAlpha = (id == IDM_BAR_ALPHA_LOW) ? 96 :
                                              ((id == IDM_BAR_ALPHA_HIGH) ? 210 : 148);
            SaveConfig(ctx->config);
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDM_BAR_AUTO_HINT) {
            ctx->config.triggerBarAutoShowHint = !ctx->config.triggerBarAutoShowHint;
            SaveConfig(ctx->config);
            return 0;
        }
        if (id == IDM_THEME_SYSTEM || id == IDM_THEME_LIGHT || id == IDM_THEME_DARK) {
            ctx->config.uiThemeMode = (id == IDM_THEME_LIGHT) ? 1 : ((id == IDM_THEME_DARK) ? 2 : 0);
            SaveConfig(ctx->config);
            RebuildFontsAndTheme(st, hwnd);
            return 0;
        }
        if (id == IDM_ALLOW_ELEV_RUN) {
            if (!ctx->config.allowElevatedRunCommand) {
                if (MessageBoxW(hwnd,
                                L"开启后，当 TouchKey 以管理员身份运行时，“运行程序/命令”规则将以管理员权限执行配置中的任意程序。\n\n确定要开启吗？",
                                L"安全提示", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
                    return 0;
                }
            }
            ctx->config.allowElevatedRunCommand = !ctx->config.allowElevatedRunCommand;
            SaveConfig(ctx->config);
            return 0;
        }
        if (id == IDC_CMB_SENSITIVITY && code == CBN_SELCHANGE) {
            const int idx = static_cast<int>(SendMessageW(st->cmbSens, CB_GETCURSEL, 0, 0));
            ctx->config.minScore = (idx == 0) ? 0.65f : ((idx == 2) ? 0.80f : 0.72f);
            SaveConfig(ctx->config);
            return 0;
        }
        if (id == IDC_BTN_ADD) {
            GestureRule draft;
            draft.id = ctx->config.nextRuleId;
            draft.enabled = true;
            draft.triggerChannel = TriggerChannel::Green;
            draft.fingerCount = 1;
            draft.kind = GestureKind::BuiltinShape;
            draft.builtinShape = BuiltinShapeType::ShapeS;
            draft.actionType = ActionType::Hotkey;
            draft.hotkey.vk = 0;
            if (st->activeScopeKey != L"__ALL__" && !st->activeScopeKey.empty()) {
                draft.targetProcess = st->activeScopeKey;
            }
            if (ShowRuleEditorModal(ctx, hwnd, false, -1, draft, ctx->config.uiThemeMode)) {
                draft.id = ctx->config.nextRuleId++;
                const uint64_t newId = draft.id;
                InsertRuleAfterSameChannel(ctx->config.rules, std::move(draft));
                SaveConfig(ctx->config);
                PopulateRulesList(st);
                for (size_t vRow = 0; vRow < st->displayedRuleIndices.size(); ++vRow) {
                    const size_t idx = st->displayedRuleIndices[vRow];
                    if (idx < ctx->config.rules.size() && ctx->config.rules[idx].id == newId) {
                        SelectSingleRuleRow(st->lvRules, static_cast<int>(vRow));
                        ListView_EnsureVisible(st->lvRules, static_cast<int>(vRow), FALSE);
                        break;
                    }
                }
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_ADD_MOBILE) {
            if (OpenPresetsPickerDialog(ctx, hwnd, ctx->config.uiThemeMode)) {
                PopulateRulesList(st);
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_EDIT) {
            int row = ListView_GetNextItem(st->lvRules, -1, LVNI_SELECTED);
            if (row < 0) {
                const auto checked = GetCheckedVisibleRows(st);
                if (checked.size() == 1) row = checked[0];
            }
            size_t ruleIdx = 0;
            if (!TryGetRuleIndexForRow(st, row, ruleIdx)) {
                MessageBoxW(hwnd, L"请先在列表中选中一条规则。", L"TouchKey", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            GestureRule draft = ctx->config.rules[ruleIdx];
            if (ShowRuleEditorModal(ctx, hwnd, true, static_cast<int>(ruleIdx), draft, ctx->config.uiThemeMode)) {
                ctx->config.rules[ruleIdx] = std::move(draft);
                SaveConfig(ctx->config);
                PopulateRulesList(st);
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_DUPLICATE) {
            int row = ListView_GetNextItem(st->lvRules, -1, LVNI_SELECTED);
            if (row < 0) {
                const auto checked = GetCheckedVisibleRows(st);
                if (checked.size() == 1) row = checked[0];
            }
            size_t ruleIdx = 0;
            if (!TryGetRuleIndexForRow(st, row, ruleIdx)) {
                MessageBoxW(hwnd, L"请先选中一条要复制的规则。", L"TouchKey", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            GestureRule clone = ctx->config.rules[ruleIdx];
            clone.id = ctx->config.nextRuleId++;
            clone.name += L" (副本)";
            clone.enabled = false; // Keep disabled initially to avoid silent conflict with original
            const uint64_t newId = clone.id;
            InsertRuleAfterSameChannel(ctx->config.rules, std::move(clone));
            SaveConfig(ctx->config);
            PopulateRulesList(st);
            for (size_t vRow = 0; vRow < st->displayedRuleIndices.size(); ++vRow) {
                const size_t idx = st->displayedRuleIndices[vRow];
                if (idx < ctx->config.rules.size() && ctx->config.rules[idx].id == newId) {
                    SelectSingleRuleRow(st->lvRules, static_cast<int>(vRow));
                    ListView_EnsureVisible(st->lvRules, static_cast<int>(vRow), FALSE);
                    break;
                }
            }
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDC_BTN_DELETE) {
            const auto checkedRows = GetCheckedVisibleRows(st);
            if (!checkedRows.empty()) {
                std::vector<size_t> toErase;
                toErase.reserve(checkedRows.size());
                for (int r : checkedRows) {
                    size_t ruleIdx = 0;
                    if (TryGetRuleIndexForRow(st, r, ruleIdx)) {
                        toErase.push_back(ruleIdx);
                    }
                }
                if (!toErase.empty()) {
                    const std::wstring msgText = (toErase.size() == 1)
                        ? (L"确定删除已勾选的规则“" + ctx->config.rules[toErase[0]].name + L"”吗？")
                        : (L"确定批量删除已勾选的 " + std::to_wstring(toErase.size()) + L" 条规则吗？");
                    if (MessageBoxW(hwnd, msgText.c_str(), L"确认删除", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                        std::sort(toErase.begin(), toErase.end(), std::greater<size_t>());
                        for (size_t idx : toErase) {
                            if (idx < ctx->config.rules.size()) {
                                ctx->config.rules.erase(ctx->config.rules.begin() + static_cast<ptrdiff_t>(idx));
                            }
                        }
                        SaveConfig(ctx->config);
                        PopulateRulesList(st);
                        if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
                    }
                }
                return 0;
            }

            const int row = ListView_GetNextItem(st->lvRules, -1, LVNI_SELECTED);
            size_t ruleIdx = 0;
            if (!TryGetRuleIndexForRow(st, row, ruleIdx)) {
                MessageBoxW(hwnd, L"请先勾选或选中要删除的规则（可在左侧复选框区域上下滑动批量勾选）。", L"TouchKey", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            const std::wstring msgText = L"确定删除规则“" + ctx->config.rules[ruleIdx].name + L"”吗？";
            if (MessageBoxW(hwnd, msgText.c_str(), L"确认删除", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                ctx->config.rules.erase(ctx->config.rules.begin() + static_cast<ptrdiff_t>(ruleIdx));
                SaveConfig(ctx->config);
                PopulateRulesList(st);
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_TEST) {
            int row = ListView_GetNextItem(st->lvRules, -1, LVNI_SELECTED);
            if (row < 0) {
                const auto checked = GetCheckedVisibleRows(st);
                if (checked.size() == 1) row = checked[0];
            }
            size_t ruleIdx = 0;
            if (!TryGetRuleIndexForRow(st, row, ruleIdx)) {
                MessageBoxW(hwnd, L"请先选中一条规则再测试动作。", L"TouchKey", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            const auto rule = ctx->config.rules[ruleIdx];
            if (rule.actionType == ActionType::CloseWindow) {
                MessageBoxW(hwnd, L"“关闭前台窗口”动作在真实手势触发时会关闭当前活动窗口，这里不做误关演示。", L"提示", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (IsMouseClickAction(rule.actionType)) {
                MessageBoxW(hwnd, L"鼠标点击动作在真实手势触发时会直接点击手指轻点处的目标，这里不做原地自点击演示。", L"提示", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            if (IsMouseScrollAction(rule.actionType)) {
                MessageBoxW(hwnd, L"鼠标滚动动作在真实手势触发时会滚动手指起滑处的窗口内容（支持短划与持续滑动），这里不做原地滚动演示。", L"提示", MB_OK | MB_ICONINFORMATION);
                return 0;
            }
            HWND targetHwnd = (ctx->lastRealFgHwnd && IsWindow(ctx->lastRealFgHwnd)) ? ctx->lastRealFgHwnd : hwnd;
            std::wstring err;
            if (!ExecuteAction(rule, targetHwnd, err, nullptr, ctx->config.allowElevatedRunCommand)) {
                MessageBoxW(hwnd, err.c_str(), L"执行失败", MB_OK | MB_ICONWARNING);
            } else if (ctx->onShowToast) {
                ctx->onShowToast(ctx, L"已测试: " + RuleActionDisplayText(rule), true);
            }
            return 0;
        }
        break;
    }
    case WM_NOTIFY: {
        if (!st || !st->ctx) break;
        const auto* hdr = reinterpret_cast<const NMHDR*>(lParam);
        if (hdr->idFrom == IDC_LV_RULES && hdr->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
            }
            if (cd->nmcd.dwDrawStage == CDDS_POSTPAINT) {
                if (st->rowTouchMode == RowTouchMode::Dragging && st->dragDropBefore >= 0) {
                    const int itemCount = ListView_GetItemCount(st->lvRules);
                    if (itemCount > 0) {
                        RECT cliRc = {};
                        GetClientRect(st->lvRules, &cliRc);
                        const int headerBottom = GetListViewHeaderBottom(st->lvRules);
                        const float sc = static_cast<float>(st->dpi) / 96.0f;

                        Gdiplus::Graphics g(cd->nmcd.hdc);
                        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                        g.SetClip(Gdiplus::RectF(
                            static_cast<float>(cliRc.left),
                            static_cast<float>(headerBottom),
                            static_cast<float>(std::max<int>(0, cliRc.right - cliRc.left)),
                            static_cast<float>(std::max<int>(0, cliRc.bottom - headerBottom))));

                        if (st->dragRow >= 0 && st->dragRow < itemCount) {
                            RECT dragRc = {};
                            if (ListView_GetItemRect(st->lvRules, st->dragRow, &dragRc, LVIR_BOUNDS) &&
                                dragRc.bottom > headerBottom && dragRc.top < cliRc.bottom) {
                                const float rx = static_cast<float>(cliRc.left) + 2.0f * sc;
                                const float rw = std::max(10.0f, static_cast<float>(cliRc.right - cliRc.left) - 4.0f * sc);
                                const float ry = static_cast<float>(dragRc.top) + 1.0f;
                                const float rh = std::max(4.0f, static_cast<float>(dragRc.bottom - dragRc.top) - 2.0f);
                                Gdiplus::SolidBrush hlBr(Gdiplus::Color(48, 37, 99, 235));
                                g.FillRectangle(&hlBr, rx, ry, rw, rh);
                                Gdiplus::Pen hlPen(Gdiplus::Color(255, 37, 99, 235), std::max(1.5f, 2.0f * sc));
                                g.DrawRectangle(&hlPen, rx, ry, rw, rh);
                            }
                        }

                        int lineY = -1;
                        if (st->dragDropBefore < itemCount) {
                            RECT targetRc = {};
                            if (ListView_GetItemRect(st->lvRules, st->dragDropBefore, &targetRc, LVIR_BOUNDS)) {
                                lineY = targetRc.top;
                            }
                        } else {
                            RECT lastRc = {};
                            if (ListView_GetItemRect(st->lvRules, itemCount - 1, &lastRc, LVIR_BOUNDS)) {
                                lineY = lastRc.bottom;
                            }
                        }
                        if (lineY >= headerBottom - 2 && lineY <= cliRc.bottom + 2) {
                            const float yF = static_cast<float>(std::clamp<int>(lineY, headerBottom + 1, std::max<int>(headerBottom + 1, cliRc.bottom - 2)));
                            const float x0 = static_cast<float>(cliRc.left) + 8.0f * sc;
                            const float x1 = static_cast<float>(cliRc.right) - 8.0f * sc;
                            Gdiplus::Pen linePen(Gdiplus::Color(255, 37, 99, 235), std::max(2.5f, 3.0f * sc));
                            g.DrawLine(&linePen, x0, yF, x1, yF);
                            const float dotR = std::max(3.5f, 4.5f * sc);
                            Gdiplus::SolidBrush dotBr(Gdiplus::Color(255, 37, 99, 235));
                            g.FillEllipse(&dotBr, x0 - dotR, yF - dotR, dotR * 2.0f, dotR * 2.0f);
                            g.FillEllipse(&dotBr, x1 - dotR, yF - dotR, dotR * 2.0f, dotR * 2.0f);
                        }
                    }
                }
                return CDRF_DODEFAULT;
            }
            const int row = static_cast<int>(cd->nmcd.dwItemSpec);
            size_t ruleIdx = 0;
            if (!TryGetRuleIndexForRow(st, row, ruleIdx)) {
                return CDRF_DODEFAULT;
            }
            const auto& rule = st->ctx->config.rules[ruleIdx];
            if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                ApplyChannelRowCustomDraw(cd, rule.triggerChannel, st->palette.dark);
                if (st->rowTouchMode == RowTouchMode::Dragging && row == st->dragRow) {
                    cd->clrTextBk = st->palette.dark ? RGB(30, 58, 138) : RGB(219, 234, 254);
                }
                if (!rule.enabled) {
                    cd->clrText = st->palette.dark ? RGB(100, 116, 139) : RGB(148, 163, 184);
                }
                return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
            }
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                ApplyChannelRowCustomDraw(cd, rule.triggerChannel, st->palette.dark);
                if (st->rowTouchMode == RowTouchMode::Dragging && row == st->dragRow) {
                    cd->clrTextBk = st->palette.dark ? RGB(30, 58, 138) : RGB(219, 234, 254);
                }
                if (!rule.enabled) {
                    cd->clrText = st->palette.dark ? RGB(100, 116, 139) : RGB(148, 163, 184);
                }
                if (cd->iSubItem == 3 || cd->iSubItem == 4) {
                    return CDRF_NOTIFYPOSTPAINT | CDRF_NEWFONT;
                }
                return CDRF_NEWFONT;
            }
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPOSTPAINT | CDDS_SUBITEM)) {
                if (cd->iSubItem == 3) {
                    RECT subRc = {};
                    if (ListView_GetSubItemRect(st->lvRules, row, 3, LVIR_BOUNDS, &subRc)) {
                        DrawRuleToggleSwitch(cd->nmcd.hdc, subRc, rule.enabled, st->dpi);
                    }
                } else if (cd->iSubItem == 4) {
                    RECT subRc = {};
                    if (ListView_GetSubItemRect(st->lvRules, row, 4, LVIR_BOUNDS, &subRc)) {
                        const bool active = (st->rowTouchMode == RowTouchMode::Dragging && row == st->dragRow);
                        DrawRuleDragHandle(cd->nmcd.hdc, subRc, active, st->dpi, st->palette.dark);
                    }
                }
                return CDRF_DODEFAULT;
            }
            return CDRF_DODEFAULT;
        }
        if (st->updatingList) break;
        if (hdr->idFrom == IDC_LV_RULES && hdr->code == LVN_ITEMCHANGED) {
            const auto* lv = reinterpret_cast<const NMLISTVIEW*>(lParam);
            if ((lv->uChanged & LVIF_STATE) && ((lv->uOldState ^ lv->uNewState) & LVIS_STATEIMAGEMASK)) {
                UpdateDeleteButtonLabel(st);
            }
            return 0;
        }
        if (hdr->idFrom == IDC_LV_RULES && hdr->code == LVN_COLUMNCLICK) {
            const auto* lv = reinterpret_cast<const NMLISTVIEW*>(lParam);
            if (lv->iSubItem == 0) {
                const int count = ListView_GetItemCount(st->lvRules);
                if (count > 0) {
                    const bool allChecked = (static_cast<int>(GetCheckedVisibleRows(st).size()) == count);
                    st->updatingList = true;
                    for (int i = 0; i < count; ++i) {
                        ListView_SetCheckState(st->lvRules, i, allChecked ? FALSE : TRUE);
                    }
                    st->updatingList = false;
                    UpdateDeleteButtonLabel(st);
                }
            }
            return 0;
        }
        if (hdr->idFrom == IDC_LV_RULES && hdr->code == NM_DBLCLK) {
            const auto* ia = reinterpret_cast<const NMITEMACTIVATE*>(lParam);
            if (ia->iSubItem == 3 || ia->iSubItem == 4 || ia->ptAction.x <= Dpi(st->dpi, 36)) {
                return 0;
            }
            PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_EDIT, BN_CLICKED), 0);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        ShowWindow(hwnd, SW_HIDE);
        ShowToastMessage(L"TouchKey 已最小化到托盘运行（双击程序或托盘图标可重新打开）", true, 1600);
        return 0;
    case WM_DESTROY:
        if (st) {
            CleanupSettingsState(st);
            g_settingsState = nullptr;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

void OpenSettingsWindow(AppContext* ctx) {
    if (!ctx) return;
    if (ctx->settingsHwnd && IsWindow(ctx->settingsHwnd)) {
        ShowWindow(ctx->settingsHwnd, SW_RESTORE);
        ShowWindow(ctx->settingsHwnd, SW_SHOW);
        SetWindowPos(ctx->settingsHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetWindowPos(ctx->settingsHwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetForegroundWindow(ctx->settingsHwnd);
        RefreshSettingsControls(ctx);
        return;
    }

    static bool classesRegistered = false;
    if (!classesRegistered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SettingsWndProc;
        wc.hInstance = ctx->hInstance;
        wc.hIcon = reinterpret_cast<HICON>(LoadImageW(
            ctx->hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
        wc.hIconSm = reinterpret_cast<HICON>(LoadImageW(
            ctx->hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
            GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
        if (!wc.hIcon) {
            wc.hIcon = CreateAppTrayIcon(true);
        }
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = nullptr;
        wc.lpszClassName = kSettingsClass;
        RegisterClassExW(&wc);

        WNDCLASSEXW dc = {};
        dc.cbSize = sizeof(dc);
        dc.lpfnWndProc = DiagCanvasProc;
        dc.hInstance = ctx->hInstance;
        dc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        dc.lpszClassName = kDiagCanvasClass;
        RegisterClassExW(&dc);

        WNDCLASSEXW sc = {};
        sc.cbSize = sizeof(sc);
        sc.lpfnWndProc = ScopeTabsProc;
        sc.hInstance = ctx->hInstance;
        sc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        sc.lpszClassName = kScopeTabsClass;
        RegisterClassExW(&sc);

        classesRegistered = true;
    }

    const RECT monRc = GetTouchMonitorRect();
    const UINT dpi = GetDpiForMonitorRect(monRc);
    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = std::min<int>(S(1120), (monRc.right - monRc.left) - S(40));
    const int winH = std::min<int>(S(680), (monRc.bottom - monRc.top) - S(40));
    const int posX = monRc.left + ((monRc.right - monRc.left) - winW) / 2;
    const int posY = monRc.top + ((monRc.bottom - monRc.top) - winH) / 2;

    auto* st = new SettingsUiState();
    st->ctx = ctx;
    st->dpi = dpi;
    st->palette = ResolveUiPalette(ctx->config.uiThemeMode);
    st->autostartCached = IsAutostartEnabled();
    st->font = CreateUiFont(dpi, 10, FW_NORMAL);
    st->fontBold = CreateUiFont(dpi, 10, FW_SEMIBOLD);
    st->fontSmall = CreateUiFont(dpi, 9, FW_NORMAL);
    st->bgCardBrush = CreateSolidBrush(st->palette.cardBg);
    g_settingsState = st;

    HWND hwnd = CreateWindowExW(
        0,
        kSettingsClass,
        L"TouchKey · 触屏手势工具",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        posX, posY, winW, winH,
        nullptr, nullptr, ctx->hInstance, nullptr);
    if (!hwnd) {
        CleanupSettingsState(st);
        g_settingsState = nullptr;
        return;
    }
    st->hwnd = hwnd;
    ctx->settingsHwnd = hwnd;

    ApplyWindowThemeAttributes(hwnd, st->palette);

    st->chkEnabled = CreateWindowExW(0, L"BUTTON", L"手势已启用", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                     0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_CHK_ENABLED), ctx->hInstance, nullptr);
    st->chkTriggerBar = CreateWindowExW(0, L"BUTTON", L"悬浮条", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_CHK_TRIGGER_BAR), ctx->hInstance, nullptr);
    st->chkToast = CreateWindowExW(0, L"BUTTON", L"轻提示", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                   0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_CHK_TOAST), ctx->hInstance, nullptr);
    st->chkAutostart = CreateWindowExW(0, L"BUTTON", L"开机自启", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                       0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_CHK_AUTOSTART), ctx->hInstance, nullptr);

    st->lblSens = CreateWindowExW(0, L"STATIC", L"灵敏度:", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                  0, 0, 10, 10, hwnd, nullptr, ctx->hInstance, nullptr);
    st->cmbSens = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                  0, 0, 10, 200, hwnd, reinterpret_cast<HMENU>(IDC_CMB_SENSITIVITY), ctx->hInstance, nullptr);
    SendMessageW(st->cmbSens, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"宽松 (0.65)"));
    SendMessageW(st->cmbSens, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"标准 (0.72)"));
    SendMessageW(st->cmbSens, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"严格 (0.80)"));

    st->btnElevate = CreateWindowExW(0, L"BUTTON", ctx->isElevated ? L"已获管理员" : L"以管理员重启",
                                     WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                     0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ELEVATE), ctx->hInstance, nullptr);
    EnableWindow(st->btnElevate, !ctx->isElevated);

    st->btnCheatSheet = CreateWindowExW(0, L"BUTTON", L"悬浮说明",
                                        WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_CHEATSHEET), ctx->hInstance, nullptr);
    st->btnTouchSettings = CreateWindowExW(0, L"BUTTON", L"系统手势",
                                           WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                           0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_TOUCH_SETTINGS), ctx->hInstance, nullptr);
    st->btnMore = CreateWindowExW(0, L"BUTTON", L"更多 ▾",
                                  WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_MORE), ctx->hInstance, nullptr);
    st->btnExit = CreateWindowExW(0, L"BUTTON", L"退出",
                                  WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_EXIT), ctx->hInstance, nullptr);

    st->scopeTabsHwnd = CreateWindowExW(0, kScopeTabsClass, L"", WS_CHILD | WS_VISIBLE,
                                        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_SCOPE_TABS), ctx->hInstance, nullptr);
    SetWindowLongPtrW(st->scopeTabsHwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));

    st->lblRulesHint = CreateWindowExW(0, L"STATIC", kDefaultRulesHint,
                                       WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                       0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_LBL_RULES_HINT), ctx->hInstance, nullptr);

    st->lvRules = CreateWindowExW(0, WC_LISTVIEWW, L"",
                                  WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_LV_RULES), ctx->hInstance, nullptr);
    ListView_SetExtendedListViewStyle(st->lvRules, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);
    ConfigureListViewTouchInput(st->lvRules);
    st->rowHeightImgList = ImageList_Create(1, S(36), ILC_COLOR32, 1, 1);
    if (st->rowHeightImgList) {
        ListView_SetImageList(st->lvRules, st->rowHeightImgList, LVSIL_SMALL);
    }
    SetWindowSubclass(st->lvRules, RulesListSubclassProc, 1, reinterpret_cast<DWORD_PTR>(st));

    LVCOLUMNW col = {};
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = 120;
    col.pszText = const_cast<LPWSTR>(L"选择 / 规则名称");
    ListView_InsertColumn(st->lvRules, 0, &col);
    col.pszText = const_cast<LPWSTR>(L"指法与手势");
    ListView_InsertColumn(st->lvRules, 1, &col);
    col.pszText = const_cast<LPWSTR>(L"触发动作");
    ListView_InsertColumn(st->lvRules, 2, &col);
    col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
    col.fmt = LVCFMT_CENTER;
    col.pszText = const_cast<LPWSTR>(L"启用");
    ListView_InsertColumn(st->lvRules, 3, &col);
    col.pszText = const_cast<LPWSTR>(L"排序");
    ListView_InsertColumn(st->lvRules, 4, &col);

    st->btnAdd = CreateWindowExW(0, L"BUTTON", L"+ 新建", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                 0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ADD), ctx->hInstance, nullptr);
    st->btnAddMobile = CreateWindowExW(0, L"BUTTON", L"+ 手势包", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                       0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ADD_MOBILE), ctx->hInstance, nullptr);
    st->btnEdit = CreateWindowExW(0, L"BUTTON", L"编辑", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_EDIT), ctx->hInstance, nullptr);
    st->btnDuplicate = CreateWindowExW(0, L"BUTTON", L"复制", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                       0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_DUPLICATE), ctx->hInstance, nullptr);
    st->btnDelete = CreateWindowExW(0, L"BUTTON", L"删除", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                    0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_DELETE), ctx->hInstance, nullptr);
    st->btnTest = CreateWindowExW(0, L"BUTTON", L"测试动作", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_TEST), ctx->hInstance, nullptr);

    st->diagCanvas = CreateWindowExW(0, kDiagCanvasClass, L"", WS_CHILD | WS_VISIBLE,
                                     0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_DIAG_CANVAS), ctx->hInstance, nullptr);

    for (HWND h : {st->lblSens, st->cmbSens, st->lvRules}) {
        ApplyFont(h, st->font);
    }
    ApplyFont(st->lblRulesHint, st->fontSmall);
    ApplyListViewTheme(st);

    LayoutSettingsWindow(st, hwnd);
    RefreshSettingsControls(ctx);

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
}

void RefreshSettingsControls(AppContext* ctx) {
    if (!g_settingsState || !ctx) return;
    g_settingsState->autostartCached = IsAutostartEnabled();
    for (HWND h : {g_settingsState->chkEnabled, g_settingsState->chkTriggerBar,
                   g_settingsState->chkToast, g_settingsState->chkAutostart,
                   g_settingsState->btnElevate}) {
        if (h) InvalidateRect(h, nullptr, FALSE);
    }
    SyncSensitivityCombo(g_settingsState);
    PopulateRulesList(g_settingsState);
    RefreshDiagnosticCanvas(ctx);
}

void RefreshDiagnosticCanvas(AppContext* ctx) {
    if (!g_settingsState || !g_settingsState->diagCanvas || !ctx ||
        !ctx->settingsHwnd || !IsWindowVisible(ctx->settingsHwnd)) {
        return;
    }
    if (g_settingsState->rowTouchMode != RowTouchMode::None ||
        g_settingsState->swipeSelecting ||
        g_settingsState->switchDragging) {
        return;
    }
    const ULONGLONG now = GetTickCount64();
    const bool textChanged = (ctx->lastDiagnosticText != g_settingsState->lastDiagRenderedText);
    if (!textChanged && (now - g_settingsState->lastDiagRepaintMs) < 40ULL) {
        return;
    }
    g_settingsState->lastDiagRepaintMs = now;
    g_settingsState->lastDiagRenderedText = ctx->lastDiagnosticText;
    InvalidateRect(g_settingsState->diagCanvas, nullptr, FALSE);
}

} // namespace touchkey
