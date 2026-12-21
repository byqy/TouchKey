#include "tray_and_toast.h"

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
HICON g_currentTrayIcon = nullptr;

Gdiplus::GraphicsPath* CreateRoundedRectPath(float x, float y, float w, float h, float r) {
    auto* path = new Gdiplus::GraphicsPath();
    const float d = r * 2.0f;
    if (d > w) r = w * 0.5f;
    if (d > h) r = h * 0.5f;
    const float dd = r * 2.0f;
    path->AddArc(x, y, dd, dd, 180.0f, 90.0f);
    path->AddArc(x + w - dd, y, dd, dd, 270.0f, 90.0f);
    path->AddArc(x + w - dd, y + h - dd, dd, dd, 0.0f, 90.0f);
    path->AddArc(x, y + h - dd, dd, dd, 90.0f, 90.0f);
    path->CloseFigure();
    return path;
}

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

        Gdiplus::GraphicsPath* bg = CreateRoundedRectPath(1.0f, 1.0f, 30.0f, 30.0f, 8.0f);
        const Gdiplus::Color topColor = enabled ? Gdiplus::Color(255, 37, 130, 246)
                                                : Gdiplus::Color(255, 118, 126, 138);
        const Gdiplus::Color botColor = enabled ? Gdiplus::Color(255, 18, 86, 198)
                                                : Gdiplus::Color(255, 86, 92, 102);
        Gdiplus::LinearGradientBrush bgBrush(Gdiplus::PointF(0, 0), Gdiplus::PointF(0, 32),
                                             topColor, botColor);
        g.FillPath(&bgBrush, bg);
        delete bg;

        // Stylized 'S' gesture wave + touch dot
        Gdiplus::Pen wavePen(Gdiplus::Color(255, 255, 255, 255), 3.0f);
        wavePen.SetStartCap(Gdiplus::LineCapRound);
        wavePen.SetEndCap(Gdiplus::LineCapRound);
        wavePen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawBezier(&wavePen,
                     Gdiplus::PointF(21.5f, 8.5f),
                     Gdiplus::PointF(7.0f, 5.5f),
                     Gdiplus::PointF(7.0f, 17.5f),
                     Gdiplus::PointF(16.0f, 16.0f));
        g.DrawBezier(&wavePen,
                     Gdiplus::PointF(16.0f, 16.0f),
                     Gdiplus::PointF(25.0f, 14.5f),
                     Gdiplus::PointF(24.0f, 26.5f),
                     Gdiplus::PointF(10.0f, 23.0f));

        Gdiplus::SolidBrush dotBrush(enabled ? Gdiplus::Color(255, 130, 255, 196)
                                             : Gdiplus::Color(255, 210, 214, 220));
        g.FillEllipse(&dotBrush, 19.0f, 6.0f, 5.5f, 5.5f);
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
    g_currentTrayIcon = icon;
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
    g_currentTrayIcon = icon;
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

    const UINT dpi = GetDpiForSystem();
    const float scale = static_cast<float>(dpi) / 96.0f;
    const float fontSize = 15.0f * scale;
    const float padX = 24.0f * scale;
    const float padY = 12.0f * scale;

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);

    Gdiplus::FontFamily fontFamily(L"Microsoft YaHei UI");
    Gdiplus::Font font(&fontFamily, fontSize, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
    Gdiplus::RectF bound;
    {
        Gdiplus::Graphics tmp(screenDc);
        tmp.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        tmp.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0, 0), &bound);
    }

    const int maxW = std::max(200, static_cast<int>(GetSystemMetrics(SM_CXSCREEN) * 0.7f));
    const int width = std::clamp(static_cast<int>(std::ceil(bound.Width + padX * 2.0f + 14.0f * scale)),
                                 static_cast<int>(160.0f * scale), maxW);
    const int height = std::max(static_cast<int>(42.0f * scale),
                                static_cast<int>(std::ceil(bound.Height + padY * 2.0f)));

    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = width;
    bi.bV5Height = -height;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    void* bits = nullptr;
    HBITMAP dib = CreateDIBSection(screenDc, reinterpret_cast<BITMAPINFO*>(&bi),
                                   DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(memDc);
        ReleaseDC(nullptr, screenDc);
        return;
    }

    HGDIOBJ oldBmp = SelectObject(memDc, dib);
    {
        Gdiplus::Bitmap bmp(width, height, width * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        Gdiplus::GraphicsPath* pill = CreateRoundedRectPath(
            1.0f, 1.0f, static_cast<float>(width - 2), static_cast<float>(height - 2),
            static_cast<float>(height) * 0.48f);
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(232, 24, 28, 36));
        g.FillPath(&bgBrush, pill);
        Gdiplus::Pen borderPen(isSuccess ? Gdiplus::Color(180, 68, 178, 255)
                                         : Gdiplus::Color(160, 240, 145, 70),
                               1.5f * scale);
        g.DrawPath(&borderPen, pill);
        delete pill;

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

    const int screenW = GetSystemMetrics(SM_CXSCREEN);
    POINT dstPos = {(screenW - width) / 2, static_cast<int>(28.0f * scale)};
    POINT srcPos = {0, 0};
    SIZE wndSize = {width, height};
    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(g_toastHwnd, screenDc, &dstPos, &wndSize, memDc, &srcPos, 0, &bf, ULW_ALPHA);
    ShowWindow(g_toastHwnd, SW_SHOWNOACTIVATE);
    SetWindowPos(g_toastHwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SetTimer(g_toastHwnd, kToastTimerId, durationMs, nullptr);

    SelectObject(memDc, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void DestroyToastWindow() {
    if (g_toastHwnd) {
        KillTimer(g_toastHwnd, kToastTimerId);
        DestroyWindow(g_toastHwnd);
        g_toastHwnd = nullptr;
    }
}

} // namespace touchkey
