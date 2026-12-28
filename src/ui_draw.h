#pragma once

#include "gesture_recognizer.h"
#include "win_raii.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>

#include <vector>

namespace touchkey {

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r);

class LayeredSurface {
public:
    LayeredSurface(int width, int height);
    ~LayeredSurface();

    LayeredSurface(const LayeredSurface&) = delete;
    LayeredSurface& operator=(const LayeredSurface&) = delete;

    bool Valid() const { return dib_ != nullptr && bits_ != nullptr && memDc_ != nullptr; }
    int Width() const { return width_; }
    int Height() const { return height_; }
    BYTE* Bits() const { return static_cast<BYTE*>(bits_); }
    HDC MemDc() const { return memDc_; }

    bool Commit(HWND hwnd, POINT dstPos, BYTE sourceAlpha = 255) const;

private:
    int width_ = 0;
    int height_ = 0;
    HDC screenDc_ = nullptr;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    void* bits_ = nullptr;
};

bool IsSynthesizedTouchMouse();

RECT GetPrimaryMonitorRect();
RECT GetTouchMonitorRect();
UINT GetDpiForMonitorRect(const RECT& rc);
POINT NormalizedToMonitorPixel(const Point2D& pt, float screenAspect, const RECT& monRc);

struct UiPalette {
    bool dark = false;
    COLORREF windowBg = RGB(243, 246, 250);
    COLORREF cardBg = RGB(255, 255, 255);
    COLORREF cardBorder = RGB(226, 232, 240);
    COLORREF surfaceSubtle = RGB(241, 245, 249);
    COLORREF textPrimary = RGB(30, 41, 59);
    COLORREF textMuted = RGB(100, 116, 139);
    COLORREF accent = RGB(37, 99, 235);
    COLORREF listBg = RGB(255, 255, 255);
};

bool IsSystemDarkModeEnabled();
UiPalette ResolveUiPalette(int themeMode);
void ApplyWindowThemeAttributes(HWND hwnd, const UiPalette& pal);

void DrawFittedPolyline(Gdiplus::Graphics& g,
                        const std::vector<Point2D>& pts,
                        const Gdiplus::RectF& box,
                        const Gdiplus::Color& lineColor,
                        float lineWidth,
                        bool drawStartEndDots);

void DrawDirectionArrow(Gdiplus::Graphics& g, DirectionType dir, const Gdiplus::RectF& box, float scale);
void DrawTapPreview(Gdiplus::Graphics& g, bool isDoubleTap, const Gdiplus::RectF& box, float scale);

LRESULT ApplyChannelRowCustomDraw(NMLVCUSTOMDRAW* cd, TriggerChannel ch, bool darkMode = false);

} // namespace touchkey
