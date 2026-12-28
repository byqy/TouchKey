#include "tray_and_toast.h"
#include "ui_draw.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <gdiplus.h>
#include <shellapi.h>

#include <algorithm>
#include <cmath>

namespace touchkey {

namespace {

constexpr UINT kTrayIconId = 1;
constexpr wchar_t kToastClassName[] = L"TouchKey_Toast_Window";
constexpr UINT_PTR kToastTimerId = 9001;

HWND g_toastHwnd = nullptr;

LRESULT CALLBACK ToastWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_TIMER && wParam == kToastTimerId) {
        KillTimer(hwnd, kToastTimerId);
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    }
    if (msg == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

HICON CreateAppTrayIcon(bool enabled) {
    constexpr int kSize = 32;
    Gdiplus::Bitmap bmp(kSize, kSize, PixelFormat32bppARGB);
    {
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        // Matching deep slate-navy squircle
        Gdiplus::GraphicsPath bg;
        AddRoundedRectPath(bg, 1.0f, 1.0f, 30.0f, 30.0f, 7.5f);
        const Gdiplus::Color topColor = enabled ? Gdiplus::Color(255, 30, 41, 59)
                                                : Gdiplus::Color(255, 71, 85, 105);
        const Gdiplus::Color botColor = enabled ? Gdiplus::Color(255, 15, 23, 42)
                                                : Gdiplus::Color(255, 51, 65, 85);
        Gdiplus::LinearGradientBrush bgBrush(Gdiplus::PointF(0.0f, 1.0f), Gdiplus::PointF(32.0f, 31.0f),
                                             topColor, botColor);
        g.FillPath(&bgBrush, &bg);
        Gdiplus::Pen rimPen(Gdiplus::Color(135, 100, 116, 139), 1.0f);
        g.DrawPath(&rimPen, &bg);

        // Left vertical 3-color trigger bar dots (G / Y / R)
        const float dotX = 9.0f;
        const float dotR = 2.5f;
        const float dotYs[3] = {8.8f, 16.0f, 23.2f};
        const Gdiplus::Color dotCols[3] = {
            enabled ? Gdiplus::Color(255, 34, 197, 94)  : Gdiplus::Color(255, 148, 163, 184),
            enabled ? Gdiplus::Color(255, 245, 158, 11) : Gdiplus::Color(255, 148, 163, 184),
            enabled ? Gdiplus::Color(255, 239, 68, 68)  : Gdiplus::Color(255, 148, 163, 184),
        };
        Gdiplus::GraphicsPath pill;
        AddRoundedRectPath(pill, 5.0f, 4.8f, 8.0f, 22.4f, 4.0f);
        Gdiplus::SolidBrush pillBr(Gdiplus::Color(100, 15, 23, 42));
        g.FillPath(&pillBr, &pill);
        for (int i = 0; i < 3; ++i) {
            Gdiplus::SolidBrush db(dotCols[i]);
            g.FillEllipse(&db, dotX - dotR, dotYs[i] - dotR, dotR * 2.0f, dotR * 2.0f);
        }

        // Right sweeping gesture curve + touch endpoint dot
        Gdiplus::LinearGradientBrush curveBr(
            Gdiplus::PointF(12.5f, 27.5f), Gdiplus::PointF(27.0f, 5.0f),
            enabled ? Gdiplus::Color(255, 56, 189, 248) : Gdiplus::Color(255, 148, 163, 184),
            Gdiplus::Color(255, 248, 250, 252));
        curveBr.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        Gdiplus::Pen wavePen(&curveBr, 2.8f);
        wavePen.SetStartCap(Gdiplus::LineCapRound);
        wavePen.SetEndCap(Gdiplus::LineCapRound);
        wavePen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawBezier(&wavePen,
                     Gdiplus::PointF(16.0f, 23.6f),
                     Gdiplus::PointF(25.2f, 23.0f),
                     Gdiplus::PointF(15.2f, 14.2f),
                     Gdiplus::PointF(23.5f, 9.2f));

        Gdiplus::Pen ringPen(enabled ? Gdiplus::Color(145, 125, 211, 252)
                                     : Gdiplus::Color(100, 203, 213, 225), 1.0f);
        g.DrawEllipse(&ringPen, 23.5f - 3.6f, 9.2f - 3.6f, 7.2f, 7.2f);
        Gdiplus::SolidBrush tipBrush(Gdiplus::Color(255, 248, 250, 252));
        g.FillEllipse(&tipBrush, 23.5f - 2.0f, 9.2f - 2.0f, 4.0f, 4.0f);
    }

    HICON icon = nullptr;
    if (bmp.GetHICON(&icon) == Gdiplus::Ok && icon) {
        return icon;
    }
    return LoadIconW(nullptr, IDI_APPLICATION);
}

bool InitTrayIcon(HWND ownerHwnd, UINT callbackMsg, HICON icon, const std::wstring& tip) {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = callbackMsg;
    nid.hIcon = icon;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_DELETE, &nid);
    return Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void UpdateTrayIcon(HWND ownerHwnd, HICON icon, const std::wstring& tip) {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_ICON | NIF_TIP;
    nid.hIcon = icon;
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void RemoveTrayIcon(HWND ownerHwnd) {
    NOTIFYICONDATAW nid = {};
    nid.cbSize = sizeof(nid);
    nid.hWnd = ownerHwnd;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
}

bool InitToastWindow(HINSTANCE hInstance) {
    if (g_toastHwnd) {
        return true;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = ToastWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kToastClassName;
    RegisterClassExW(&wc);

    g_toastHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kToastClassName,
        L"",
        WS_POPUP,
        0, 0, 10, 10,
        nullptr, nullptr, hInstance, nullptr);
    return g_toastHwnd != nullptr;
}

void ShowToastMessage(const std::wstring& text, bool isSuccess, UINT durationMs) {
    if (!g_toastHwnd || text.empty()) {
        return;
    }

    const RECT monRc = GetTouchMonitorRect();
    const int monW = std::max<int>(640, monRc.right - monRc.left);
    const UINT dpi = GetDpiForMonitorRect(monRc);
    const float scale = static_cast<float>(dpi) / 96.0f;
    const float fontSize = 15.0f * scale;
    const float padX = 24.0f * scale;
    const float padY = 12.0f * scale;

    Gdiplus::FontFamily fontFamily(L"Microsoft YaHei UI");
    Gdiplus::Font font(&fontFamily, fontSize, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF bound;
    {
        ScopedReleaseDc screenDc(nullptr, GetDC(nullptr));
        if (screenDc) {
            Gdiplus::Graphics tmp(screenDc.Get());
            tmp.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            tmp.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0, 0), &bound);
        }
    }

    const int maxW = std::max(200, static_cast<int>(monW * 0.7f));
    const int width = std::clamp(static_cast<int>(std::ceil(bound.Width + padX * 2.0f + 14.0f * scale)),
                                 static_cast<int>(160.0f * scale), maxW);
    const int height = std::max(static_cast<int>(42.0f * scale),
                                static_cast<int>(std::ceil(bound.Height + padY * 2.0f)));

    LayeredSurface surface(width, height);
    if (!surface.Valid()) {
        return;
    }

    {
        Gdiplus::Bitmap bmp(width, height, width * 4, PixelFormat32bppPARGB, surface.Bits());
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        Gdiplus::GraphicsPath pill;
        AddRoundedRectPath(pill, 1.0f, 1.0f, static_cast<float>(width - 2), static_cast<float>(height - 2),
                           static_cast<float>(height) * 0.48f);
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(232, 24, 28, 36));
        g.FillPath(&bgBrush, &pill);
        Gdiplus::Pen borderPen(isSuccess ? Gdiplus::Color(180, 68, 178, 255)
                                         : Gdiplus::Color(160, 240, 145, 70),
                               1.5f * scale);
        g.DrawPath(&borderPen, &pill);

        // Status dot
        const float dotSize = 9.0f * scale;
        const float dotX = padX * 0.72f;
        const float dotY = (static_cast<float>(height) - dotSize) * 0.5f;
        Gdiplus::SolidBrush dotBrush(isSuccess ? Gdiplus::Color(255, 74, 222, 128)
                                               : Gdiplus::Color(255, 251, 191, 36));
        g.FillEllipse(&dotBrush, dotX, dotY, dotSize, dotSize);

        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(Gdiplus::StringAlignmentNear);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::RectF textRect(dotX + dotSize + 10.0f * scale, 0.0f,
                                static_cast<float>(width) - (dotX + dotSize + 10.0f * scale + padX * 0.72f),
                                static_cast<float>(height));
        Gdiplus::SolidBrush textBrush(Gdiplus::Color(255, 245, 247, 250));
        g.DrawString(text.c_str(), -1, &font, textRect, &fmt, &textBrush);
    }

    const POINT dstPos = {monRc.left + (monW - width) / 2, monRc.top + static_cast<int>(28.0f * scale)};
    surface.Commit(g_toastHwnd, dstPos, 255);
    ShowWindow(g_toastHwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(g_toastHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(g_toastHwnd, kToastTimerId, durationMs, nullptr);
}

void DestroyToastWindow() {
    if (g_toastHwnd) {
        KillTimer(g_toastHwnd, kToastTimerId);
        DestroyWindow(g_toastHwnd);
        g_toastHwnd = nullptr;
    }
}

} // namespace touchkey
