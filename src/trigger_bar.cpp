#include "trigger_bar.h"
#include "action_executor.h"
#include "cheatsheet_overlay.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace touchkey {

namespace {

constexpr wchar_t kTriggerBarClass[] = L"TouchKey_TriggerBar_Window";
constexpr wchar_t kColorTintClass[] = L"TouchKey_ColorTint_Overlay";
constexpr wchar_t kTrailClass[] = L"TouchKey_ColorTrail_Overlay";
constexpr wchar_t kChannelHintClass[] = L"TouchKey_ChannelHint_Overlay";

constexpr UINT_PTR kHubLongPressTimerId = 601;
constexpr UINT kHubLongPressMs = 450;

constexpr ULONG_PTR kTouchMouseSignatureMask = 0xFFFFFF00;
constexpr ULONG_PTR kTouchMouseSignature = 0xFF515700;

constexpr BYTE kBarIdleAlpha = 148;
constexpr BYTE kBarActiveAlpha = 248;
constexpr BYTE kTintOverlayAlpha = 40;
constexpr COLORREF kTrailColorKey = RGB(1, 1, 1);

HWND g_barHwnd = nullptr;
HWND g_tintHwnd = nullptr;
HWND g_trailHwnd = nullptr;
HWND g_hintHwnd = nullptr;
HWND g_hostHwnd = nullptr;
TriggerBarCallbacks g_callbacks = {};

bool g_visible = true;
bool g_collapsed = false;
float g_xRatio = 0.02f;
float g_yRatio = 0.50f;
TriggerChannel g_activeChannel = TriggerChannel::None;
int g_joystickNudgePx = 0;

// Cached screen geometry for current bar window
int g_barLeft = 0;
int g_barTop = 0;
int g_barW = 56;
int g_barH = 224;
UINT g_dpi = 96;
int g_lastScreenW = 0;
int g_lastScreenH = 0;
UINT g_lastDpi = 96;

// Hub button interaction state (shared between WM_POINTER and WM_LBUTTON)
bool g_hubDown = false;
bool g_hubDragging = false;
bool g_hubLongPressFired = false;
bool g_hubUsingPointer = false;
UINT32 g_hubPointerId = 0;
POINT g_hubDownScreenPt = {};
int g_hubDragOffsetX = 0;
int g_hubDragOffsetY = 0;

// Color channel hold & drawing hand state (native WM_POINTER + desktop mouse fallback)
bool g_colorHoldActive = false;
bool g_colorHoldUsingPointer = false;
UINT32 g_colorHoldPointerId = 0;
int g_colorHoldOriginX = 0;
std::vector<TouchContact> g_pointerDrawContacts;

// Live trail overlay state
std::vector<POINT> g_trailPts;
RECT g_lastTrailBounds = {};
bool g_hasTrailBounds = false;
int g_scrollHoleX = 0;
int g_scrollHoleY = 0;
bool g_hasScrollHole = false;

int S(int px) {
    return MulDiv(px, static_cast<int>(g_dpi), 96);
}

int ScreenW() {
    return std::max(640, GetSystemMetrics(SM_CXSCREEN));
}

int ScreenH() {
    return std::max(480, GetSystemMetrics(SM_CYSCREEN));
}

bool IsSynthesizedTouchMouse() {
    const ULONG_PTR extra = static_cast<ULONG_PTR>(GetMessageExtraInfo());
    return (extra & kTouchMouseSignatureMask) == kTouchMouseSignature;
}

COLORREF ChannelColorRef(TriggerChannel ch) {
    switch (ch) {
    case TriggerChannel::Green: return RGB(34, 197, 94);
    case TriggerChannel::Yellow: return RGB(245, 158, 11);
    case TriggerChannel::Red: return RGB(239, 68, 68);
    case TriggerChannel::None: return RGB(100, 116, 139);
    }
    return RGB(100, 116, 139);
}

Gdiplus::Color ChannelGdiColor(TriggerChannel ch, BYTE alpha = 255) {
    switch (ch) {
    case TriggerChannel::Green: return Gdiplus::Color(alpha, 34, 197, 94);
    case TriggerChannel::Yellow: return Gdiplus::Color(alpha, 245, 158, 11);
    case TriggerChannel::Red: return Gdiplus::Color(alpha, 239, 68, 68);
    case TriggerChannel::None: return Gdiplus::Color(alpha, 100, 116, 139);
    }
    return Gdiplus::Color(alpha, 100, 116, 139);
}

Gdiplus::Color ChannelAccentText(TriggerChannel ch) {
    switch (ch) {
    case TriggerChannel::Green: return Gdiplus::Color(255, 134, 239, 172);
    case TriggerChannel::Yellow: return Gdiplus::Color(255, 253, 224, 71);
    case TriggerChannel::Red: return Gdiplus::Color(255, 252, 165, 165);
    case TriggerChannel::None: return Gdiplus::Color(255, 226, 232, 240);
    }
    return Gdiplus::Color(255, 226, 232, 240);
}

std::wstring ChannelTitleText(TriggerChannel ch) {
    switch (ch) {
    case TriggerChannel::Green: return L"绿键手势 · 单指绘制";
    case TriggerChannel::Yellow: return L"黄键手势 · 单指绘制";
    case TriggerChannel::Red: return L"红键手势 · 单指绘制";
    case TriggerChannel::None: return L"";
    }
    return L"";
}

Gdiplus::GraphicsPath* CreateRoundedRectPath(float x, float y, float w, float h, float r) {
    auto* path = new Gdiplus::GraphicsPath();
    if (r * 2.0f > w) r = w * 0.5f;
    if (r * 2.0f > h) r = h * 0.5f;
    const float d = r * 2.0f;
    path->AddArc(x, y, d, d, 180.0f, 90.0f);
    path->AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path->AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path->AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path->CloseFigure();
    return path;
}

// Local button centers inside the TriggerBar window
POINT GetLocalSlotCenter(int slot) {
    if (g_collapsed) {
        return {g_barW / 2, g_barH / 2};
    }
    const int cx = g_barW / 2;
    const int pad = S(7);
    const int btn = S(42);
    const int gap = S(14);
    return {cx, pad + btn / 2 + slot * (btn + gap)};
}

int GetButtonRadiusPx() {
    return g_collapsed ? S(22) : S(21);
}

void ComputeBarRectFromLayout() {
    g_dpi = GetDpiForSystem();
    const int sw = ScreenW();
    const int sh = ScreenH();
    g_lastScreenW = sw;
    g_lastScreenH = sh;
    g_lastDpi = g_dpi;

    if (g_collapsed) {
        g_barW = S(48);
        g_barH = S(48);
    } else {
        g_barW = S(56);
        g_barH = S(7) + S(42) * 4 + S(14) * 3 + S(7); // 224dp
    }

    const int hubScreenX = static_cast<int>(std::lround(std::clamp(g_xRatio, 0.0f, 1.0f) * static_cast<float>(sw)));
    const int hubScreenY = static_cast<int>(std::lround(std::clamp(g_yRatio, 0.0f, 1.0f) * static_cast<float>(sh)));
    const int localHubX = g_barW / 2;
    const int localHubY = GetLocalSlotCenter(0).y;
    g_barLeft = std::clamp(hubScreenX - localHubX, 4, std::max(4, sw - g_barW - 4));
    g_barTop = std::clamp(hubScreenY - localHubY, 4, std::max(4, sh - g_barH - 4));
}

bool PointInHubButton(int screenX, int screenY) {
    const POINT localHub = GetLocalSlotCenter(0);
    const int hx = g_barLeft + localHub.x;
    const int hy = g_barTop + localHub.y;
    const int r = GetButtonRadiusPx() + S(4);
    const int dx = screenX - hx;
    const int dy = screenY - hy;
    return (dx * dx + dy * dy) <= (r * r);
}

TriggerChannel PointToColorChannel(int screenX, int screenY) {
    if (!g_barHwnd || !g_visible || g_collapsed) {
        return TriggerChannel::None;
    }
    RECT rc = {};
    const int left = GetWindowRect(g_barHwnd, &rc) ? rc.left : g_barLeft;
    const int top = GetWindowRect(g_barHwnd, &rc) ? rc.top : g_barTop;
    const int hitR = GetButtonRadiusPx() + S(8);
    const int hitR2 = hitR * hitR;

    const TriggerChannel channels[3] = {
        TriggerChannel::Green,
        TriggerChannel::Yellow,
        TriggerChannel::Red
    };
    TriggerChannel best = TriggerChannel::None;
    int bestD2 = hitR2;
    for (int i = 0; i < 3; ++i) {
        const POINT c = GetLocalSlotCenter(i + 1);
        const int dx = screenX - (left + c.x);
        const int dy = screenY - (top + c.y);
        const int d2 = dx * dx + dy * dy;
        if (d2 <= bestD2) {
            bestD2 = d2;
            best = channels[i];
        }
    }
    return best;
}

void EmitPointerDrawFrame() {
    if (!g_callbacks.onChannelDrawFrame) {
        return;
    }
    const int sw = ScreenW();
    const int sh = ScreenH();
    const float aspect = static_cast<float>(sw) / static_cast<float>(sh);
    TouchFrame frame;
    frame.timestampMs = GetTickCount64();
    frame.aspectRatio = aspect;
    frame.contacts = g_pointerDrawContacts;
    g_callbacks.onChannelDrawFrame(frame);
}

void HandleDrawPointerDownOrUpdate(UINT32 pid, int screenX, int screenY) {
    if (!g_colorHoldActive || g_activeChannel == TriggerChannel::None) {
        return;
    }
    if (g_colorHoldUsingPointer && pid == g_colorHoldPointerId) {
        return;
    }
    const float sw = static_cast<float>(ScreenW());
    const float sh = static_cast<float>(ScreenH());
    const float aspect = sw / sh;
    const float nx = std::clamp(static_cast<float>(screenX) / sw, 0.0f, 1.0f) * aspect;
    const float ny = std::clamp(static_cast<float>(screenY) / sh, 0.0f, 1.0f);

    bool found = false;
    for (auto& c : g_pointerDrawContacts) {
        if (c.id == pid) {
            c.x = nx;
            c.y = ny;
            found = true;
            break;
        }
    }
    if (!found) {
        g_pointerDrawContacts.push_back({pid, nx, ny});
    }
    EmitPointerDrawFrame();
}

void HandleDrawPointerUp(UINT32 pid) {
    if (!g_colorHoldActive || g_activeChannel == TriggerChannel::None) {
        return;
    }
    auto it = std::find_if(g_pointerDrawContacts.begin(), g_pointerDrawContacts.end(),
                           [pid](const TouchContact& c) { return c.id == pid; });
    if (it == g_pointerDrawContacts.end()) {
        return;
    }
    g_pointerDrawContacts.erase(it);
    EmitPointerDrawFrame();
}

void BeginColorHold(HWND hwnd, TriggerChannel ch, int screenX, bool usingPointer, UINT32 pid) {
    g_colorHoldActive = true;
    g_colorHoldUsingPointer = usingPointer;
    g_colorHoldPointerId = pid;
    g_colorHoldOriginX = screenX;
    g_pointerDrawContacts.clear();
    if (!usingPointer) {
        SetCapture(hwnd);
    }
    if (g_callbacks.onChannelHoldStart) {
        g_callbacks.onChannelHoldStart(ch, static_cast<float>(screenX));
    }
}

void UpdateColorHold(int screenX) {
    if (!g_colorHoldActive) {
        return;
    }
    if (g_callbacks.onChannelHoldMove) {
        g_callbacks.onChannelHoldMove(static_cast<float>(screenX - g_colorHoldOriginX));
    }
}

void EndColorHold(HWND hwnd) {
    if (!g_colorHoldActive) {
        return;
    }
    if (!g_colorHoldUsingPointer && hwnd && GetCapture() == hwnd) {
        ReleaseCapture();
    }
    g_colorHoldActive = false;
    g_colorHoldUsingPointer = false;
    g_colorHoldPointerId = 0;
    g_pointerDrawContacts.clear();
    if (g_callbacks.onChannelHoldEnd) {
        g_callbacks.onChannelHoldEnd();
    }
}

void RenderTriggerBar() {
    if (!g_barHwnd) {
        return;
    }

    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = g_barW;
    bi.bV5Height = -g_barH;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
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
        Gdiplus::Bitmap bmp(g_barW, g_barH, g_barW * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(bits));
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.Clear(Gdiplus::Color(0, 0, 0, 0));

        const float sc = static_cast<float>(g_dpi) / 96.0f;

        if (g_collapsed) {
            const float cx = static_cast<float>(g_barW) * 0.5f;
            const float cy = static_cast<float>(g_barH) * 0.5f;
            const float r = 21.0f * sc;

            Gdiplus::SolidBrush fill(g_hubDown ? Gdiplus::Color(235, 30, 41, 59)
                                               : Gdiplus::Color(195, 20, 26, 38));
            g.FillEllipse(&fill, cx - r, cy - r, r * 2.0f, r * 2.0f);

            Gdiplus::Pen border(g_hubDown ? Gdiplus::Color(255, 147, 197, 253)
                                          : Gdiplus::Color(190, 203, 213, 225), 1.5f * sc);
            g.DrawEllipse(&border, cx - r, cy - r, r * 2.0f, r * 2.0f);

            // Three mini colored dots representing Green/Yellow/Red
            const float dr = 3.8f * sc;
            const float spread = 9.0f * sc;
            Gdiplus::SolidBrush gb(Gdiplus::Color(255, 34, 197, 94));
            Gdiplus::SolidBrush yb(Gdiplus::Color(255, 245, 158, 11));
            Gdiplus::SolidBrush rb(Gdiplus::Color(255, 239, 68, 68));
            g.FillEllipse(&gb, cx - spread - dr, cy - dr, dr * 2.0f, dr * 2.0f);
            g.FillEllipse(&yb, cx - dr, cy - dr, dr * 2.0f, dr * 2.0f);
            g.FillEllipse(&rb, cx + spread - dr, cy - dr, dr * 2.0f, dr * 2.0f);
        } else {
            // Pill container background
            Gdiplus::GraphicsPath* pill = CreateRoundedRectPath(
                1.0f, 1.0f,
                static_cast<float>(g_barW) - 2.0f,
                static_cast<float>(g_barH) - 2.0f,
                static_cast<float>(g_barW) * 0.5f - 1.0f);
            Gdiplus::SolidBrush bg(Gdiplus::Color(190, 15, 23, 42));
            g.FillPath(&bg, pill);
            Gdiplus::Pen border(Gdiplus::Color(150, 148, 163, 184), 1.2f * sc);
            g.DrawPath(&border, pill);
            delete pill;

            // Slot 0: Hub button
            {
                const POINT c = GetLocalSlotCenter(0);
                const float r = 19.0f * sc;
                Gdiplus::SolidBrush hubFill(g_hubDown ? Gdiplus::Color(240, 51, 65, 85)
                                                      : Gdiplus::Color(200, 39, 50, 68));
                g.FillEllipse(&hubFill, c.x - r, c.y - r, r * 2.0f, r * 2.0f);
                Gdiplus::Pen hubBorder(g_hubDown ? Gdiplus::Color(255, 147, 197, 253)
                                                 : Gdiplus::Color(160, 203, 213, 225), 1.2f * sc);
                g.DrawEllipse(&hubBorder, c.x - r, c.y - r, r * 2.0f, r * 2.0f);

                // Clean 3-bar menu/handle icon
                Gdiplus::Pen iconPen(Gdiplus::Color(240, 226, 232, 240), 2.0f * sc);
                iconPen.SetStartCap(Gdiplus::LineCapRound);
                iconPen.SetEndCap(Gdiplus::LineCapRound);
                const float hw = 7.5f * sc;
                const float dy = 5.0f * sc;
                g.DrawLine(&iconPen, static_cast<float>(c.x) - hw, static_cast<float>(c.y) - dy,
                           static_cast<float>(c.x) + hw, static_cast<float>(c.y) - dy);
                g.DrawLine(&iconPen, static_cast<float>(c.x) - hw, static_cast<float>(c.y),
                           static_cast<float>(c.x) + hw, static_cast<float>(c.y));
                g.DrawLine(&iconPen, static_cast<float>(c.x) - hw, static_cast<float>(c.y) + dy,
                           static_cast<float>(c.x) + hw, static_cast<float>(c.y) + dy);
            }

            // Slots 1..3: Green, Yellow, Red
            const TriggerChannel channels[3] = {
                TriggerChannel::Green,
                TriggerChannel::Yellow,
                TriggerChannel::Red
            };
            for (int i = 0; i < 3; ++i) {
                const TriggerChannel ch = channels[i];
                const POINT c = GetLocalSlotCenter(i + 1);
                const bool active = (g_activeChannel == ch);
                const float cx = static_cast<float>(c.x + (active ? g_joystickNudgePx : 0));
                const float cy = static_cast<float>(c.y);
                const float r = active ? (20.5f * sc) : (18.5f * sc);

                if (active) {
                    const float haloR = 24.0f * sc;
                    Gdiplus::SolidBrush halo(ChannelGdiColor(ch, 115));
                    g.FillEllipse(&halo, cx - haloR, cy - haloR, haloR * 2.0f, haloR * 2.0f);
                }

                Gdiplus::SolidBrush fill(ChannelGdiColor(ch, active ? 255 : 228));
                g.FillEllipse(&fill, cx - r, cy - r, r * 2.0f, r * 2.0f);

                Gdiplus::Pen ring(active ? Gdiplus::Color(255, 255, 255, 255)
                                         : Gdiplus::Color(160, 255, 255, 255),
                                  active ? (2.6f * sc) : (1.3f * sc));
                g.DrawEllipse(&ring, cx - r, cy - r, r * 2.0f, r * 2.0f);
            }
        }
    }

    const bool isLit = (g_activeChannel != TriggerChannel::None) || g_hubDown || g_hubDragging;
    POINT dstPos = {g_barLeft, g_barTop};
    POINT srcPos = {0, 0};
    SIZE wndSize = {g_barW, g_barH};
    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = isLit ? kBarActiveAlpha : kBarIdleAlpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(g_barHwnd, screenDc, &dstPos, &wndSize, memDc, &srcPos, 0, &bf, ULW_ALPHA);

    SelectObject(memDc, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void RenderChannelHintOverlay(TriggerChannel ch,
                              const AppConfig& cfg,
                              const std::wstring& foregroundExeLower) {
    if (!g_hintHwnd || ch == TriggerChannel::None) {
        return;
    }

    const auto entries = CollectChannelCheatSheetEntries(cfg, foregroundExeLower, ch);
    const float sc = static_cast<float>(g_dpi) / 96.0f;
    const int sw = ScreenW();
    const int sh = ScreenH();

    const bool twoCol = (entries.size() > 10);
    const float padX = 18.0f * sc;
    const float headerH = 44.0f * sc;
    const float rowH = 32.0f * sc;
    const float colGap = 18.0f * sc;
    const float maxH = static_cast<float>(sh) * 0.80f;
    const int maxRowsPerCol = std::max(4, static_cast<int>(std::floor((maxH - headerH - 22.0f * sc) / rowH)));
    const int cols = twoCol ? 2 : 1;
    const int capacity = cols * maxRowsPerCol;
    const int shownCount = std::min<int>(static_cast<int>(entries.size()), capacity);
    const int overflowCount = std::max(0, static_cast<int>(entries.size()) - shownCount);
    const int rows = std::max(1, (shownCount == 0) ? 2 : ((shownCount + cols - 1) / cols));

    const float colW = twoCol ? (356.0f * sc) : (396.0f * sc);
    const float extraOverflowH = (overflowCount > 0) ? (22.0f * sc) : 0.0f;
    const int width = std::min(static_cast<int>(std::ceil(padX * 2.0f + colW * static_cast<float>(cols) + (twoCol ? colGap : 0.0f))),
                               static_cast<int>(sw * 0.88f));
    const int height = std::min(static_cast<int>(std::ceil(headerH + static_cast<float>(rows) * rowH + extraOverflowH + 18.0f * sc)),
                                static_cast<int>(sh * 0.84f));
    const float actualColW = (static_cast<float>(width) - padX * 2.0f - (twoCol ? colGap : 0.0f)) / static_cast<float>(cols);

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

    HDC screenDc = GetDC(nullptr);
    HDC memDc = CreateCompatibleDC(screenDc);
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

        Gdiplus::GraphicsPath* card = CreateRoundedRectPath(
            1.5f, 1.5f, static_cast<float>(width) - 3.0f, static_cast<float>(height) - 3.0f, 14.0f * sc);
        Gdiplus::SolidBrush bg(Gdiplus::Color(182, 15, 23, 42));
        g.FillPath(&bg, card);
        Gdiplus::Pen border(ChannelGdiColor(ch, 210), 1.8f * sc);
        g.DrawPath(&border, card);
        delete card;

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font titleFont(&ff, 14.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font badgeFont(&ff, 11.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font rowFont(&ff, 11.5f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font tipFont(&ff, 10.5f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat leftSf;
        leftSf.SetAlignment(Gdiplus::StringAlignmentNear);
        leftSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        leftSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        leftSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat centerSf;
        centerSf.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        centerSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        centerSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        // Header dot + title + foreground app badge
        const float dotR = 6.0f * sc;
        Gdiplus::SolidBrush dotBrush(ChannelGdiColor(ch, 255));
        g.FillEllipse(&dotBrush, padX, headerH * 0.5f - dotR, dotR * 2.0f, dotR * 2.0f);

        Gdiplus::SolidBrush titleBrush(ChannelAccentText(ch));
        const std::wstring title = ChannelTitleText(ch);
        g.DrawString(title.c_str(), -1, &titleFont,
                     Gdiplus::RectF(padX + dotR * 2.0f + 8.0f * sc, 0.0f, 180.0f * sc, headerH),
                     &leftSf, &titleBrush);

        if (!foregroundExeLower.empty()) {
            const float bw = 112.0f * sc;
            const float bh = 22.0f * sc;
            const float bx = static_cast<float>(width) - padX - bw;
            const float by = (headerH - bh) * 0.5f;
            Gdiplus::GraphicsPath* fgPill = CreateRoundedRectPath(bx, by, bw, bh, 11.0f * sc);
            Gdiplus::SolidBrush fgBg(Gdiplus::Color(85, 148, 163, 184));
            g.FillPath(&fgBg, fgPill);
            delete fgPill;
            Gdiplus::SolidBrush fgText(Gdiplus::Color(255, 226, 232, 240));
            g.DrawString(foregroundExeLower.c_str(), -1, &tipFont,
                         Gdiplus::RectF(bx + 6.0f * sc, by, bw - 12.0f * sc, bh), &centerSf, &fgText);
        }

        Gdiplus::Pen divPen(Gdiplus::Color(70, 148, 163, 184), 1.0f);
        g.DrawLine(&divPen, padX, headerH, static_cast<float>(width) - padX, headerH);

        const float bodyTop = headerH + 6.0f * sc;
        if (entries.empty()) {
            Gdiplus::StringFormat wrapSf;
            wrapSf.SetAlignment(Gdiplus::StringAlignmentCenter);
            wrapSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            Gdiplus::SolidBrush emptyBrush(Gdiplus::Color(255, 203, 213, 225));
            const std::wstring msg = L"当前颜色通道暂无手势\n可在设置 →「+ 常用手势包」→「全选颜色通道」导入";
            g.DrawString(msg.c_str(), -1, &rowFont,
                         Gdiplus::RectF(padX, bodyTop, static_cast<float>(width) - padX * 2.0f, rowH * 2.0f),
                         &wrapSf, &emptyBrush);
        } else {
            // Measure max gesture & rule name widths so all three sub-columns align cleanly across every row.
            float maxGestureW = 0.0f;
            float maxNameW = 0.0f;
            for (int i = 0; i < shownCount; ++i) {
                const auto& e = entries[static_cast<size_t>(i)];
                Gdiplus::RectF gb;
                g.MeasureString(e.gestureText.c_str(), -1, &badgeFont, Gdiplus::PointF(0, 0), &gb);
                if (gb.Width > maxGestureW) maxGestureW = gb.Width;
                Gdiplus::RectF nb;
                g.MeasureString(e.nameText.c_str(), -1, &rowFont, Gdiplus::PointF(0, 0), &nb);
                if (nb.Width > maxNameW) maxNameW = nb.Width;
            }

            const float gap1 = 10.0f * sc;
            const float gap2 = 10.0f * sc;
            const float pillW = std::clamp(maxGestureW + 18.0f * sc, 82.0f * sc, actualColW * 0.36f);
            const float remainAfterPill = std::max(60.0f * sc, actualColW - pillW - gap1 - gap2);
            const float nameW = std::clamp(maxNameW + 4.0f * sc, 72.0f * sc, remainAfterPill * 0.52f);
            const float actionW = std::max(36.0f * sc, actualColW - pillW - gap1 - nameW - gap2);
            const float pillH = 22.0f * sc;

            Gdiplus::SolidBrush pillFill(ChannelGdiColor(ch, 88));
            Gdiplus::Pen pillBorder(ChannelGdiColor(ch, 165), 1.0f);
            Gdiplus::SolidBrush pillText(Gdiplus::Color(255, 248, 250, 252));
            Gdiplus::SolidBrush nameText(Gdiplus::Color(255, 241, 245, 249));
            Gdiplus::SolidBrush actText(Gdiplus::Color(255, 148, 163, 184));
            Gdiplus::SolidBrush rowAltBg(Gdiplus::Color(14, 255, 255, 255));

            for (int i = 0; i < shownCount; ++i) {
                const auto& e = entries[static_cast<size_t>(i)];
                const int col = twoCol ? (i / rows) : 0;
                const int row = twoCol ? (i % rows) : i;
                const float rx = padX + static_cast<float>(col) * (actualColW + colGap);
                const float ry = bodyTop + static_cast<float>(row) * rowH;

                if (row % 2 == 1) {
                    Gdiplus::GraphicsPath* altBgPath = CreateRoundedRectPath(
                        rx - 4.0f * sc, ry + 2.0f * sc, actualColW + 8.0f * sc, rowH - 4.0f * sc, 6.0f * sc);
                    g.FillPath(&rowAltBg, altBgPath);
                    delete altBgPath;
                }

                // Column 1: Gesture pill (left-aligned inside pill so finger counts line up vertically)
                const float py = ry + (rowH - pillH) * 0.5f;
                Gdiplus::GraphicsPath* pill = CreateRoundedRectPath(rx, py, pillW, pillH, 7.0f * sc);
                g.FillPath(&pillFill, pill);
                g.DrawPath(&pillBorder, pill);
                delete pill;

                g.DrawString(e.gestureText.c_str(), -1, &badgeFont,
                             Gdiplus::RectF(rx + 8.0f * sc, py, pillW - 12.0f * sc, pillH),
                             &leftSf, &pillText);

                // Column 2: Rule name (fixed X alignment)
                const float nameX = rx + pillW + gap1;
                g.DrawString(e.nameText.c_str(), -1, &rowFont,
                             Gdiplus::RectF(nameX, ry, nameW, rowH),
                             &leftSf, &nameText);

                // Column 3: Action / Hotkey (fixed X alignment)
                const float actX = nameX + nameW + gap2;
                g.DrawString(e.actionText.c_str(), -1, &rowFont,
                             Gdiplus::RectF(actX, ry, actionW, rowH),
                             &leftSf, &actText);
            }

            if (twoCol) {
                const float divX = padX + actualColW + colGap * 0.5f;
                g.DrawLine(&divPen, divX, bodyTop + 4.0f * sc,
                           divX, bodyTop + static_cast<float>(rows) * rowH - 4.0f * sc);
            }
        }

        if (overflowCount > 0) {
            const float ovY = bodyTop + static_cast<float>(rows) * rowH;
            const std::wstring ov = L"… 还有 " + std::to_wstring(overflowCount) + L" 条规则";
            Gdiplus::SolidBrush ovBrush(Gdiplus::Color(255, 148, 163, 184));
            g.DrawString(ov.c_str(), -1, &tipFont,
                         Gdiplus::RectF(padX, ovY, static_cast<float>(width) - padX * 2.0f, 20.0f * sc),
                         &centerSf, &ovBrush);
        }
    }

    const int dstX = std::max(S(6), (sw - width) / 2);
    const int dstY = std::max(S(8), (sh - height) / 2);

    POINT dstPos = {dstX, dstY};
    POINT srcPos = {0, 0};
    SIZE wndSize = {width, height};
    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 235;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(g_hintHwnd, screenDc, &dstPos, &wndSize, memDc, &srcPos, 0, &bf, ULW_ALPHA);

    SelectObject(memDc, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void EnforceOverlayZOrder() {
    if (g_tintHwnd && IsWindowVisible(g_tintHwnd)) {
        SetWindowPos(g_tintHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (g_trailHwnd && IsWindowVisible(g_trailHwnd)) {
        SetWindowPos(g_trailHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (g_hintHwnd && IsWindowVisible(g_hintHwnd)) {
        SetWindowPos(g_hintHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
    if (g_barHwnd && IsWindowVisible(g_barHwnd)) {
        SetWindowPos(g_barHwnd, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    }
}

void HandleHubDown(HWND hwnd, int screenX, int screenY, bool usingPointer, UINT32 pointerId) {
    g_hubDown = true;
    g_hubDragging = false;
    g_hubLongPressFired = false;
    g_hubUsingPointer = usingPointer;
    g_hubPointerId = pointerId;
    g_hubDownScreenPt = {screenX, screenY};
    g_hubDragOffsetX = screenX - g_barLeft;
    g_hubDragOffsetY = screenY - g_barTop;
    SetCapture(hwnd);
    SetTimer(hwnd, kHubLongPressTimerId, kHubLongPressMs, nullptr);
    RenderTriggerBar();
}

void HandleHubMove(HWND hwnd, int screenX, int screenY) {
    if (!g_hubDown || g_hubLongPressFired) {
        return;
    }
    const int dragThresh = S(10);
    if (!g_hubDragging) {
        const int dx = screenX - g_hubDownScreenPt.x;
        const int dy = screenY - g_hubDownScreenPt.y;
        if ((dx * dx + dy * dy) < (dragThresh * dragThresh)) {
            return;
        }
        g_hubDragging = true;
        KillTimer(hwnd, kHubLongPressTimerId);
    }

    const int sw = ScreenW();
    const int sh = ScreenH();
    g_barLeft = std::clamp(screenX - g_hubDragOffsetX, 0, std::max(0, sw - g_barW));
    g_barTop = std::clamp(screenY - g_hubDragOffsetY, 0, std::max(0, sh - g_barH));
    SetWindowPos(hwnd, HWND_TOPMOST, g_barLeft, g_barTop, g_barW, g_barH, SWP_NOACTIVATE);
}

void HandleHubUp(HWND hwnd, int screenX, int screenY, bool canceled) {
    if (!g_hubDown) {
        return;
    }
    KillTimer(hwnd, kHubLongPressTimerId);
    if (GetCapture() == hwnd) {
        ReleaseCapture();
    }

    const bool wasDragging = g_hubDragging;
    const bool wasLongPress = g_hubLongPressFired;

    g_hubDown = false;
    g_hubDragging = false;
    g_hubLongPressFired = false;
    g_hubUsingPointer = false;
    g_hubPointerId = 0;

    if (!canceled && !wasLongPress) {
        if (wasDragging) {
            const int sw = ScreenW();
            const int sh = ScreenH();
            const int hubScreenX = g_barLeft + g_barW / 2;
            const int hubScreenY = g_barTop + GetLocalSlotCenter(0).y;
            g_xRatio = std::clamp(static_cast<float>(hubScreenX) / static_cast<float>(sw), 0.0f, 1.0f);
            g_yRatio = std::clamp(static_cast<float>(hubScreenY) / static_cast<float>(sh), 0.0f, 1.0f);
            ComputeBarRectFromLayout();
            RenderTriggerBar();
            if (g_callbacks.onLayoutChanged) {
                g_callbacks.onLayoutChanged(g_collapsed, g_xRatio, g_yRatio);
            }
            return;
        } else {
            // Short tap toggles collapsed/expanded while keeping Hub circle anchored in place.
            const int oldHubScreenX = g_barLeft + g_barW / 2;
            const int oldHubScreenY = g_barTop + GetLocalSlotCenter(0).y;
            g_xRatio = std::clamp(static_cast<float>(oldHubScreenX) / static_cast<float>(ScreenW()), 0.0f, 1.0f);
            g_yRatio = std::clamp(static_cast<float>(oldHubScreenY) / static_cast<float>(ScreenH()), 0.0f, 1.0f);
            g_collapsed = !g_collapsed;
            ComputeBarRectFromLayout();
            RenderTriggerBar();
            if (g_callbacks.onLayoutChanged) {
                g_callbacks.onLayoutChanged(g_collapsed, g_xRatio, g_yRatio);
            }
            return;
        }
    }

    UNREFERENCED_PARAMETER(screenX);
    UNREFERENCED_PARAMETER(screenY);
    RenderTriggerBar();
}

LRESULT CALLBACK TriggerBarWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_TIMER: {
        if (wParam == kHubLongPressTimerId) {
            KillTimer(hwnd, kHubLongPressTimerId);
            if (g_hubDown && !g_hubDragging && !g_hubLongPressFired) {
                if (GetCapture() == hwnd) {
                    ReleaseCapture();
                }
                // Reset Hub interaction state BEFORE opening modal popup menu so TrackPopupMenu
                // swallowing WM_POINTERUP can never leave g_hubDown stuck true.
                g_hubDown = false;
                g_hubDragging = false;
                g_hubLongPressFired = false;
                g_hubUsingPointer = false;
                g_hubPointerId = 0;
                RenderTriggerBar();
                if (g_callbacks.onRequestQuickMenu) {
                    const bool openLeft = (g_barLeft + g_barW / 2) >= (ScreenW() / 2);
                    const int menuX = openLeft ? g_barLeft : (g_barLeft + g_barW);
                    const int menuY = g_barTop + GetLocalSlotCenter(0).y;
                    g_callbacks.onRequestQuickMenu(menuX, menuY);
                }
            }
            return 0;
        }
        break;
    }
    case WM_POINTERDOWN: {
        const int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        if (g_colorHoldActive && g_activeChannel != TriggerChannel::None) {
            if (!g_colorHoldUsingPointer || pid != g_colorHoldPointerId) {
                HandleDrawPointerDownOrUpdate(pid, sx, sy);
            }
            return 0;
        }
        if (g_activeChannel == TriggerChannel::None && !g_hubDown) {
            if (PointInHubButton(sx, sy)) {
                HandleHubDown(hwnd, sx, sy, true, pid);
            } else if (!g_collapsed) {
                const TriggerChannel hit = PointToColorChannel(sx, sy);
                if (hit != TriggerChannel::None) {
                    BeginColorHold(hwnd, hit, sx, true, pid);
                }
            }
        }
        return 0;
    }
    case WM_POINTERUPDATE: {
        const int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        if (g_colorHoldActive && g_colorHoldUsingPointer && pid == g_colorHoldPointerId) {
            UpdateColorHold(sx);
            return 0;
        }
        if (g_colorHoldActive && g_activeChannel != TriggerChannel::None &&
            (!g_colorHoldUsingPointer || pid != g_colorHoldPointerId)) {
            HandleDrawPointerDownOrUpdate(pid, sx, sy);
            return 0;
        }
        if (g_hubDown && g_hubUsingPointer && pid == g_hubPointerId) {
            HandleHubMove(hwnd, sx, sy);
        }
        return 0;
    }
    case WM_POINTERUP: {
        const int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        if (g_colorHoldActive && g_colorHoldUsingPointer && pid == g_colorHoldPointerId) {
            EndColorHold(hwnd);
            return 0;
        }
        if (g_colorHoldActive && g_activeChannel != TriggerChannel::None &&
            (!g_colorHoldUsingPointer || pid != g_colorHoldPointerId)) {
            HandleDrawPointerUp(pid);
            return 0;
        }
        if (g_hubDown && g_hubUsingPointer && pid == g_hubPointerId) {
            HandleHubUp(hwnd, sx, sy, false);
        }
        return 0;
    }
    case WM_POINTERCAPTURECHANGED: {
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        if (g_colorHoldActive && g_colorHoldUsingPointer && pid == g_colorHoldPointerId) {
            EndColorHold(hwnd);
            return 0;
        }
        if (g_colorHoldActive && g_activeChannel != TriggerChannel::None &&
            (!g_colorHoldUsingPointer || pid != g_colorHoldPointerId)) {
            HandleDrawPointerUp(pid);
            return 0;
        }
        if (g_hubDown && g_hubUsingPointer && pid == g_hubPointerId) {
            HandleHubUp(hwnd, g_hubDownScreenPt.x, g_hubDownScreenPt.y, true);
        }
        return 0;
    }
    case WM_POINTERENTER:
    case WM_POINTERLEAVE:
        return 0;
    case WM_LBUTTONDOWN: {
        if (IsSynthesizedTouchMouse()) {
            return 0;
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        ClientToScreen(hwnd, &pt);
        if (g_activeChannel == TriggerChannel::None && !g_hubDown && !g_colorHoldActive) {
            if (PointInHubButton(pt.x, pt.y)) {
                HandleHubDown(hwnd, pt.x, pt.y, false, 0);
            } else if (!g_collapsed) {
                const TriggerChannel hit = PointToColorChannel(pt.x, pt.y);
                if (hit != TriggerChannel::None) {
                    BeginColorHold(hwnd, hit, pt.x, false, 0);
                }
            }
        }
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (IsSynthesizedTouchMouse()) {
            return 0;
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        ClientToScreen(hwnd, &pt);
        if (g_colorHoldActive && !g_colorHoldUsingPointer) {
            UpdateColorHold(pt.x);
            return 0;
        }
        if (g_hubDown && !g_hubUsingPointer) {
            HandleHubMove(hwnd, pt.x, pt.y);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (IsSynthesizedTouchMouse()) {
            return 0;
        }
        if (g_colorHoldActive && !g_colorHoldUsingPointer) {
            EndColorHold(hwnd);
            return 0;
        }
        if (g_hubDown && !g_hubUsingPointer) {
            POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                        static_cast<int>(static_cast<short>(HIWORD(lParam)))};
            ClientToScreen(hwnd, &pt);
            HandleHubUp(hwnd, pt.x, pt.y, false);
        }
        return 0;
    }
    case WM_CANCELMODE: {
        if (g_colorHoldActive) {
            EndColorHold(hwnd);
        }
        if (g_hubDown) {
            HandleHubUp(hwnd, g_hubDownScreenPt.x, g_hubDownScreenPt.y, true);
        }
        return 0;
    }
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK ColorTintWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        HBRUSH br = CreateSolidBrush(ChannelColorRef(g_activeChannel));
        FillRect(hdc, &ps.rcPaint, br);
        DeleteObject(br);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_POINTERDOWN: {
        const int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        HandleDrawPointerDownOrUpdate(pid, sx, sy);
        return 0;
    }
    case WM_POINTERUPDATE: {
        const int sx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int sy = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        if (g_colorHoldActive && g_colorHoldUsingPointer && pid == g_colorHoldPointerId) {
            UpdateColorHold(sx);
        } else {
            HandleDrawPointerDownOrUpdate(pid, sx, sy);
        }
        return 0;
    }
    case WM_POINTERUP:
    case WM_POINTERCAPTURECHANGED: {
        const UINT32 pid = GET_POINTERID_WPARAM(wParam);
        if (g_colorHoldActive && g_colorHoldUsingPointer && pid == g_colorHoldPointerId) {
            EndColorHold(g_barHwnd);
        } else {
            HandleDrawPointerUp(pid);
        }
        return 0;
    }
    case WM_POINTERENTER:
    case WM_POINTERLEAVE:
    case WM_LBUTTONDOWN:
    case WM_MOUSEMOVE:
    case WM_LBUTTONUP:
    case WM_RBUTTONDOWN:
    case WM_RBUTTONUP:
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK TrailWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        HBRUSH bgBrush = CreateSolidBrush(kTrailColorKey);
        FillRect(hdc, &ps.rcPaint, bgBrush);
        DeleteObject(bgBrush);

        if (!g_trailPts.empty() && g_activeChannel != TriggerChannel::None) {
            const COLORREF col = ChannelColorRef(g_activeChannel);
            const int penW = std::max(4, S(6));
            LOGBRUSH lb = {};
            lb.lbStyle = BS_SOLID;
            lb.lbColor = col;
            HPEN pen = ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
                                    static_cast<DWORD>(penW), &lb, 0, nullptr);
            HGDIOBJ oldPen = SelectObject(hdc, pen);

            if (g_trailPts.size() >= 2) {
                Polyline(hdc, g_trailPts.data(), static_cast<int>(g_trailPts.size()));
            }

            // Bright start dot
            const int dotR = std::max(5, S(7));
            HBRUSH dotBr = CreateSolidBrush(RGB(255, 255, 255));
            HGDIOBJ oldBr = SelectObject(hdc, dotBr);
            Ellipse(hdc, g_trailPts.front().x - dotR, g_trailPts.front().y - dotR,
                    g_trailPts.front().x + dotR, g_trailPts.front().y + dotR);
            SelectObject(hdc, oldBr);
            DeleteObject(dotBr);

            SelectObject(hdc, oldPen);
            DeleteObject(pen);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK ChannelHintWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    if (msg == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

bool InitTriggerBar(HINSTANCE hInstance, HWND hostHwnd, const TriggerBarCallbacks& cb) {
    g_hostHwnd = hostHwnd;
    g_callbacks = cb;

    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.hInstance = hInstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);

        wc.lpfnWndProc = TriggerBarWndProc;
        wc.lpszClassName = kTriggerBarClass;
        RegisterClassExW(&wc);

        wc.lpfnWndProc = ColorTintWndProc;
        wc.lpszClassName = kColorTintClass;
        RegisterClassExW(&wc);

        wc.lpfnWndProc = TrailWndProc;
        wc.lpszClassName = kTrailClass;
        RegisterClassExW(&wc);

        wc.lpfnWndProc = ChannelHintWndProc;
        wc.lpszClassName = kChannelHintClass;
        RegisterClassExW(&wc);
        registered = true;
    }

    const int sw = ScreenW();
    const int sh = ScreenH();

    if (!g_tintHwnd) {
        g_tintHwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kColorTintClass, L"", WS_POPUP,
            0, 0, sw, sh, nullptr, nullptr, hInstance, nullptr);
        if (g_tintHwnd) {
            SetLayeredWindowAttributes(g_tintHwnd, 0, kTintOverlayAlpha, LWA_ALPHA);
        }
    }

    if (!g_trailHwnd) {
        g_trailHwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kTrailClass, L"", WS_POPUP,
            0, 0, sw, sh, nullptr, nullptr, hInstance, nullptr);
        if (g_trailHwnd) {
            SetLayeredWindowAttributes(g_trailHwnd, kTrailColorKey, 235, LWA_COLORKEY | LWA_ALPHA);
        }
    }

    if (!g_hintHwnd) {
        g_hintHwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kChannelHintClass, L"", WS_POPUP,
            0, 0, 10, 10, nullptr, nullptr, hInstance, nullptr);
    }

    if (!g_barHwnd) {
        g_barHwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
            kTriggerBarClass, L"", WS_POPUP,
            0, 0, 56, 224, nullptr, nullptr, hInstance, nullptr);
    }

    return g_barHwnd != nullptr && g_tintHwnd != nullptr && g_trailHwnd != nullptr && g_hintHwnd != nullptr;
}

void ApplyTriggerBarConfig(const AppConfig& cfg) {
    g_visible = cfg.triggerBarVisible;
    g_collapsed = cfg.triggerBarCollapsed;
    g_xRatio = std::clamp(cfg.triggerBarXRatio, 0.0f, 1.0f);
    g_yRatio = std::clamp(cfg.triggerBarYRatio, 0.0f, 1.0f);

    if (!g_barHwnd) {
        return;
    }

    if (!g_visible) {
        CancelTriggerBarColorHold();
        if (g_activeChannel != TriggerChannel::None) {
            g_activeChannel = TriggerChannel::None;
            ClearTriggerBarLiveTrail();
            if (g_tintHwnd) ShowWindow(g_tintHwnd, SW_HIDE);
            if (g_trailHwnd) ShowWindow(g_trailHwnd, SW_HIDE);
            if (g_hintHwnd) ShowWindow(g_hintHwnd, SW_HIDE);
        }
        ShowWindow(g_barHwnd, SW_HIDE);
        return;
    }

    ComputeBarRectFromLayout();
    RenderTriggerBar();
    ShowWindow(g_barHwnd, SW_SHOWNOACTIVATE);
    EnforceOverlayZOrder();
}

void DestroyTriggerBar() {
    if (g_barHwnd) {
        KillTimer(g_barHwnd, kHubLongPressTimerId);
        DestroyWindow(g_barHwnd);
        g_barHwnd = nullptr;
    }
    if (g_tintHwnd) {
        DestroyWindow(g_tintHwnd);
        g_tintHwnd = nullptr;
    }
    if (g_trailHwnd) {
        DestroyWindow(g_trailHwnd);
        g_trailHwnd = nullptr;
    }
    if (g_hintHwnd) {
        DestroyWindow(g_hintHwnd);
        g_hintHwnd = nullptr;
    }
    g_trailPts.clear();
    g_hasTrailBounds = false;
    g_activeChannel = TriggerChannel::None;
    g_hubDown = false;
    g_hubDragging = false;
    g_hubLongPressFired = false;
    CancelTriggerBarColorHold();
    g_hostHwnd = nullptr;
}

bool IsTriggerBarHubInteracting() {
    return g_hubDown || g_hubDragging;
}

void EnsureTriggerBarTopmost() {
    if (!g_barHwnd || !g_visible || !IsWindowVisible(g_barHwnd)) {
        return;
    }
    const int sw = ScreenW();
    const int sh = ScreenH();
    const UINT dpi = GetDpiForSystem();
    if (sw != g_lastScreenW || sh != g_lastScreenH || dpi != g_lastDpi) {
        ComputeBarRectFromLayout();
        RenderTriggerBar();
        EnforceOverlayZOrder();
        return;
    }
    if (g_activeChannel != TriggerChannel::None) {
        return;
    }
    HWND topWnd = GetTopWindow(nullptr);
    if (topWnd == g_barHwnd) {
        return;
    }
    if (topWnd) {
        wchar_t cls[64] = {};
        if (GetClassNameW(topWnd, cls, static_cast<int>(std::size(cls))) > 0 &&
            wcscmp(cls, L"#32768") == 0) {
            return; // Do not cover an open Win32 popup quick menu.
        }
    }
    EnforceOverlayZOrder();
}

bool IsTriggerBarColorHoldAlive() {
    if (!g_colorHoldActive) {
        return false;
    }
    if (!g_colorHoldUsingPointer) {
        return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    }
    POINTER_INFO pi = {};
    if (!GetPointerInfo(g_colorHoldPointerId, &pi)) {
        return false;
    }
    return (pi.pointerFlags & POINTER_FLAG_INCONTACT) != 0;
}

void CancelTriggerBarColorHold() {
    if (g_colorHoldActive && !g_colorHoldUsingPointer && g_barHwnd && GetCapture() == g_barHwnd) {
        ReleaseCapture();
    }
    g_colorHoldActive = false;
    g_colorHoldUsingPointer = false;
    g_colorHoldPointerId = 0;
    g_pointerDrawContacts.clear();
}

void SetTriggerBarActiveChannel(TriggerChannel ch,
                                const AppConfig& cfg,
                                const std::wstring& foregroundExeLower,
                                bool showHint) {
    g_activeChannel = ch;
    g_joystickNudgePx = 0;
    const int sw = ScreenW();
    const int sh = ScreenH();

    if (ch == TriggerChannel::None) {
        ClearTriggerBarTintScrollHole();
        SetTriggerBarTintClickThrough(false);
        ClearTriggerBarLiveTrail();
        if (g_tintHwnd) ShowWindow(g_tintHwnd, SW_HIDE);
        if (g_trailHwnd) ShowWindow(g_trailHwnd, SW_HIDE);
        if (g_hintHwnd) ShowWindow(g_hintHwnd, SW_HIDE);
        if (g_barHwnd && g_visible) {
            RenderTriggerBar();
        }
        return;
    }

    ClearTriggerBarTintScrollHole();
    SetTriggerBarTintClickThrough(false);
    ClearTriggerBarLiveTrail();

    if (g_tintHwnd) {
        SetWindowPos(g_tintHwnd, HWND_TOPMOST, 0, 0, sw, sh, SWP_NOACTIVATE);
        InvalidateRect(g_tintHwnd, nullptr, FALSE);
        ShowWindow(g_tintHwnd, SW_SHOWNOACTIVATE);
    }

    if (g_trailHwnd) {
        SetWindowPos(g_trailHwnd, HWND_TOPMOST, 0, 0, sw, sh, SWP_NOACTIVATE);
        InvalidateRect(g_trailHwnd, nullptr, FALSE);
        ShowWindow(g_trailHwnd, SW_SHOWNOACTIVATE);
    }

    if (g_hintHwnd) {
        if (showHint) {
            RenderChannelHintOverlay(ch, cfg, foregroundExeLower);
            ShowWindow(g_hintHwnd, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(g_hintHwnd, SW_HIDE);
        }
    }

    if (g_barHwnd && g_visible) {
        RenderTriggerBar();
    }
    EnforceOverlayZOrder();
}

void SetTriggerBarChannelHintVisible(bool visible,
                                     const AppConfig& cfg,
                                     const std::wstring& foregroundExeLower) {
    if (!g_hintHwnd || g_activeChannel == TriggerChannel::None) {
        return;
    }
    if (visible) {
        RenderChannelHintOverlay(g_activeChannel, cfg, foregroundExeLower);
        ShowWindow(g_hintHwnd, SW_SHOWNOACTIVATE);
        EnforceOverlayZOrder();
    } else {
        ShowWindow(g_hintHwnd, SW_HIDE);
    }
}

void SetTriggerBarJoystickOffset(float dxPx) {
    if (!g_barHwnd || g_activeChannel == TriggerChannel::None) {
        return;
    }
    const int maxNudge = S(5);
    const int clamped = std::clamp(static_cast<int>(std::lround(dxPx * 0.35f)), -maxNudge, maxNudge);
    if (clamped == g_joystickNudgePx) {
        return;
    }
    g_joystickNudgePx = clamped;
    RenderTriggerBar();
}

void UpdateTriggerBarLiveTrail(const std::vector<Point2D>& stroke, float screenAspect) {
    if (!g_trailHwnd || g_activeChannel == TriggerChannel::None) {
        return;
    }
    const float aspect = (screenAspect > 0.1f) ? screenAspect : 1.0f;
    const float sw = static_cast<float>(ScreenW());
    const float sh = static_cast<float>(ScreenH());

    constexpr size_t kMaxTrailPoints = 96;
    const size_t startIdx = (stroke.size() > kMaxTrailPoints) ? (stroke.size() - kMaxTrailPoints) : 0;

    g_trailPts.clear();
    g_trailPts.reserve(stroke.size() - startIdx);

    const int pad = S(16);
    RECT curBounds = {};
    bool hasCur = false;

    for (size_t i = startIdx; i < stroke.size(); ++i) {
        const auto& p = stroke[i];
        const int x = static_cast<int>(std::lround((p.x / aspect) * sw));
        const int y = static_cast<int>(std::lround(p.y * sh));
        g_trailPts.push_back({x, y});
        if (!hasCur) {
            curBounds = {x - pad, y - pad, x + pad, y + pad};
            hasCur = true;
        } else {
            if (x - pad < curBounds.left) curBounds.left = x - pad;
            if (y - pad < curBounds.top) curBounds.top = y - pad;
            if (x + pad > curBounds.right) curBounds.right = x + pad;
            if (y + pad > curBounds.bottom) curBounds.bottom = y + pad;
        }
    }

    if (g_hasTrailBounds && hasCur) {
        RECT dirty = {};
        UnionRect(&dirty, &g_lastTrailBounds, &curBounds);
        InvalidateRect(g_trailHwnd, &dirty, FALSE);
        g_lastTrailBounds = curBounds;
    } else if (hasCur) {
        InvalidateRect(g_trailHwnd, &curBounds, FALSE);
        g_lastTrailBounds = curBounds;
        g_hasTrailBounds = true;
    } else if (g_hasTrailBounds) {
        InvalidateRect(g_trailHwnd, &g_lastTrailBounds, FALSE);
        g_hasTrailBounds = false;
    }
}

void ClearTriggerBarLiveTrail() {
    g_trailPts.clear();
    if (g_trailHwnd && g_hasTrailBounds) {
        InvalidateRect(g_trailHwnd, &g_lastTrailBounds, FALSE);
    }
    g_hasTrailBounds = false;
}

void SetTriggerBarTintClickThrough(bool clickThrough) {
    if (!g_tintHwnd) {
        return;
    }
    const LONG_PTR ex = GetWindowLongPtrW(g_tintHwnd, GWL_EXSTYLE);
    const LONG_PTR next = clickThrough ? (ex | WS_EX_TRANSPARENT) : (ex & ~WS_EX_TRANSPARENT);
    if (next != ex) {
        SetWindowLongPtrW(g_tintHwnd, GWL_EXSTYLE, next);
        SetWindowPos(g_tintHwnd, nullptr, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
}

void SetTriggerBarTintScrollHole(int screenX, int screenY) {
    if (!g_tintHwnd) {
        return;
    }
    const int sw = ScreenW();
    const int sh = ScreenH();
    const int hx = std::clamp(screenX, 0, sw - 1);
    const int hy = std::clamp(screenY, 0, sh - 1);
    if (g_hasScrollHole && g_scrollHoleX == hx && g_scrollHoleY == hy) {
        return;
    }
    HRGN fullRgn = CreateRectRgn(0, 0, sw, sh);
    if (!fullRgn) {
        return;
    }
    const int x0 = std::max(0, hx - 3);
    const int y0 = std::max(0, hy - 3);
    const int x1 = std::min(sw, hx + 4);
    const int y1 = std::min(sh, hy + 4);
    HRGN holeRgn = CreateRectRgn(x0, y0, x1, y1);
    if (holeRgn) {
        CombineRgn(fullRgn, fullRgn, holeRgn, RGN_DIFF);
        DeleteObject(holeRgn);
    }
    // Windows owns fullRgn once SetWindowRgn succeeds; only delete on failure.
    if (SetWindowRgn(g_tintHwnd, fullRgn, FALSE) == 0) {
        DeleteObject(fullRgn);
        return;
    }
    g_scrollHoleX = hx;
    g_scrollHoleY = hy;
    g_hasScrollHole = true;
}

void ClearTriggerBarTintScrollHole() {
    if (g_tintHwnd && g_hasScrollHole) {
        SetWindowRgn(g_tintHwnd, nullptr, FALSE);
    }
    g_hasScrollHole = false;
}

} // namespace touchkey
