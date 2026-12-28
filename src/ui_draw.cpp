#include "ui_draw.h"

#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace touchkey {

namespace {

constexpr ULONG_PTR kTouchMouseSignatureMask = 0xFFFFFF00;
constexpr ULONG_PTR kTouchMouseSignature = 0xFF515700;

enum MonitorDpiTypeCompat {
    kMdtEffectiveDpi = 0
};

using GetDpiForMonitorFn = HRESULT(WINAPI*)(HMONITOR, MonitorDpiTypeCompat, UINT*, UINT*);

} // namespace

void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (w <= 0.0f || h <= 0.0f) {
        return;
    }
    if (r * 2.0f > w) r = w * 0.5f;
    if (r * 2.0f > h) r = h * 0.5f;
    const float d = r * 2.0f;
    if (d <= 0.01f) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

LayeredSurface::LayeredSurface(int width, int height)
    : width_(std::max(1, width)), height_(std::max(1, height)) {
    screenDc_ = GetDC(nullptr);
    if (!screenDc_) {
        return;
    }
    memDc_ = CreateCompatibleDC(screenDc_);
    if (!memDc_) {
        ReleaseDC(nullptr, screenDc_);
        screenDc_ = nullptr;
        return;
    }

    BITMAPV5HEADER bi = {};
    bi.bV5Size = sizeof(BITMAPV5HEADER);
    bi.bV5Width = width_;
    bi.bV5Height = -height_;
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000;
    bi.bV5GreenMask = 0x0000FF00;
    bi.bV5BlueMask = 0x000000FF;
    bi.bV5AlphaMask = 0xFF000000;

    dib_ = CreateDIBSection(screenDc_, reinterpret_cast<BITMAPINFO*>(&bi),
                            DIB_RGB_COLORS, &bits_, nullptr, 0);
    if (!dib_ || !bits_) {
        if (dib_) {
            DeleteObject(dib_);
            dib_ = nullptr;
        }
        bits_ = nullptr;
        DeleteDC(memDc_);
        memDc_ = nullptr;
        ReleaseDC(nullptr, screenDc_);
        screenDc_ = nullptr;
        return;
    }
    oldBmp_ = SelectObject(memDc_, dib_);
}

LayeredSurface::~LayeredSurface() {
    if (memDc_ && oldBmp_) {
        SelectObject(memDc_, oldBmp_);
    }
    if (dib_) {
        DeleteObject(dib_);
    }
    if (memDc_) {
        DeleteDC(memDc_);
    }
    if (screenDc_) {
        ReleaseDC(nullptr, screenDc_);
    }
}

bool LayeredSurface::Commit(HWND hwnd, POINT dstPos, BYTE sourceAlpha) const {
    if (!hwnd || !Valid()) {
        return false;
    }
    POINT srcPos = {0, 0};
    SIZE wndSize = {width_, height_};
    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = sourceAlpha;
    bf.AlphaFormat = AC_SRC_ALPHA;
    return UpdateLayeredWindow(hwnd, screenDc_, &dstPos, &wndSize, memDc_, &srcPos, 0, &bf, ULW_ALPHA) != FALSE;
}

bool IsSynthesizedTouchMouse() {
    const ULONG_PTR extra = static_cast<ULONG_PTR>(GetMessageExtraInfo());
    return (extra & kTouchMouseSignatureMask) == kTouchMouseSignature;
}

RECT GetPrimaryMonitorRect() {
    const int w = std::max(640, GetSystemMetrics(SM_CXSCREEN));
    const int h = std::max(480, GetSystemMetrics(SM_CYSCREEN));
    return {0, 0, w, h};
}

RECT GetTouchMonitorRect() {
    UINT32 deviceCount = 0;
    if (GetPointerDevices(&deviceCount, nullptr) && deviceCount > 0) {
        std::vector<POINTER_DEVICE_INFO> devices(deviceCount);
        if (GetPointerDevices(&deviceCount, devices.data())) {
            for (UINT32 i = 0; i < deviceCount; ++i) {
                if (devices[i].pointerDeviceType == POINTER_DEVICE_TYPE_TOUCH ||
                    devices[i].pointerDeviceType == POINTER_DEVICE_TYPE_INTEGRATED_PEN) {
                    if (devices[i].monitor) {
                        MONITORINFO mi = {};
                        mi.cbSize = sizeof(mi);
                        if (GetMonitorInfoW(devices[i].monitor, &mi) &&
                            mi.rcMonitor.right > mi.rcMonitor.left &&
                            mi.rcMonitor.bottom > mi.rcMonitor.top) {
                            return mi.rcMonitor;
                        }
                    }
                }
            }
        }
    }
    return GetPrimaryMonitorRect();
}

UINT GetDpiForMonitorRect(const RECT& rc) {
    HMONITOR hMon = MonitorFromRect(&rc, MONITOR_DEFAULTTONEAREST);
    if (hMon) {
        static HMODULE shcore = LoadLibraryW(L"shcore.dll");
        static auto getDpiForMonitor = shcore
            ? reinterpret_cast<GetDpiForMonitorFn>(GetProcAddress(shcore, "GetDpiForMonitor"))
            : nullptr;
        if (getDpiForMonitor) {
            UINT dpiX = 96;
            UINT dpiY = 96;
            if (SUCCEEDED(getDpiForMonitor(hMon, kMdtEffectiveDpi, &dpiX, &dpiY)) && dpiX > 0) {
                return dpiX;
            }
        }
    }
    return GetDpiForSystem();
}

POINT NormalizedToMonitorPixel(const Point2D& pt, float screenAspect, const RECT& monRc) {
    const int monW = std::max<int>(1, monRc.right - monRc.left);
    const int monH = std::max<int>(1, monRc.bottom - monRc.top);
    const float aspect = (screenAspect > 0.1f)
        ? screenAspect
        : (static_cast<float>(monW) / static_cast<float>(monH));
    const float nx = std::clamp(pt.x / aspect, 0.0f, 1.0f);
    const float ny = std::clamp(pt.y, 0.0f, 1.0f);
    return {
        monRc.left + std::clamp(static_cast<int>(std::lround(nx * static_cast<float>(monW))), 0, monW - 1),
        monRc.top + std::clamp(static_cast<int>(std::lround(ny * static_cast<float>(monH))), 0, monH - 1)
    };
}

bool IsSystemDarkModeEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_QUERY_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD val = 1;
    DWORD type = 0;
    DWORD size = sizeof(val);
    const LONG rc = RegQueryValueExW(hKey, L"AppsUseLightTheme", nullptr, &type,
                                     reinterpret_cast<BYTE*>(&val), &size);
    RegCloseKey(hKey);
    return (rc == ERROR_SUCCESS && type == REG_DWORD && val == 0);
}

UiPalette ResolveUiPalette(int themeMode) {
    const bool useDark = (themeMode == 2) || (themeMode == 0 && IsSystemDarkModeEnabled());
    UiPalette p;
    p.dark = useDark;
    if (useDark) {
        p.windowBg = RGB(15, 23, 42);
        p.cardBg = RGB(30, 41, 59);
        p.cardBorder = RGB(51, 65, 85);
        p.surfaceSubtle = RGB(38, 50, 70);
        p.textPrimary = RGB(241, 245, 249);
        p.textMuted = RGB(148, 163, 184);
        p.accent = RGB(96, 165, 250);
        p.listBg = RGB(24, 34, 52);
    }
    return p;
}

void ApplyWindowThemeAttributes(HWND hwnd, const UiPalette& pal) {
    if (!hwnd) return;
    const BOOL darkFlag = pal.dark ? TRUE : FALSE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkFlag, sizeof(darkFlag));
    const COLORREF captionColor = pal.windowBg;
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &captionColor, sizeof(captionColor));
}

void DrawFittedPolyline(Gdiplus::Graphics& g,
                        const std::vector<Point2D>& pts,
                        const Gdiplus::RectF& box,
                        const Gdiplus::Color& lineColor,
                        float lineWidth,
                        bool drawStartEndDots) {
    if (pts.size() < 2) {
        return;
    }
    float minX = 0, maxX = 0, minY = 0, maxY = 0;
    ComputeBoundingBox(pts, minX, maxX, minY, maxY);
    const float w = std::max(maxX - minX, 0.001f);
    const float h = std::max(maxY - minY, 0.001f);
    const float pad = std::min(box.Width, box.Height) * 0.14f;
    const float availW = std::max(1.0f, box.Width - pad * 2.0f);
    const float availH = std::max(1.0f, box.Height - pad * 2.0f);
    const float scale = std::min(availW / w, availH / h);
    const float offX = box.X + (box.Width - w * scale) * 0.5f - minX * scale;
    const float offY = box.Y + (box.Height - h * scale) * 0.5f - minY * scale;

    std::vector<Gdiplus::PointF> gp;
    gp.reserve(pts.size());
    for (const auto& p : pts) {
        gp.push_back(Gdiplus::PointF(offX + p.x * scale, offY + p.y * scale));
    }

    Gdiplus::Pen pen(lineColor, lineWidth);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    g.DrawLines(&pen, gp.data(), static_cast<INT>(gp.size()));

    if (drawStartEndDots && !gp.empty()) {
        const float r = lineWidth * 1.45f;
        Gdiplus::SolidBrush startBrush(Gdiplus::Color(255, 34, 197, 94));
        Gdiplus::SolidBrush endBrush(Gdiplus::Color(255, 239, 68, 68));
        g.FillEllipse(&startBrush, gp.front().X - r, gp.front().Y - r, r * 2.0f, r * 2.0f);
        g.FillEllipse(&endBrush, gp.back().X - r, gp.back().Y - r, r * 2.0f, r * 2.0f);
    }
}

void DrawDirectionArrow(Gdiplus::Graphics& g, DirectionType dir, const Gdiplus::RectF& box, float scale) {
    const float cx = box.X + box.Width * 0.5f;
    const float cy = box.Y + box.Height * 0.5f;
    const float len = std::min(box.Width, box.Height) * 0.28f;
    const float diag = len * 0.78f;
    Gdiplus::PointF p1, p2;
    switch (dir) {
    case DirectionType::Up:        p1 = {cx, cy + len};          p2 = {cx, cy - len}; break;
    case DirectionType::Down:      p1 = {cx, cy - len};          p2 = {cx, cy + len}; break;
    case DirectionType::Left:      p1 = {cx + len, cy};          p2 = {cx - len, cy}; break;
    case DirectionType::Right:     p1 = {cx - len, cy};          p2 = {cx + len, cy}; break;
    case DirectionType::UpLeft:    p1 = {cx + diag, cy + diag};  p2 = {cx - diag, cy - diag}; break;
    case DirectionType::UpRight:   p1 = {cx - diag, cy + diag};  p2 = {cx + diag, cy - diag}; break;
    case DirectionType::DownLeft:  p1 = {cx + diag, cy - diag};  p2 = {cx - diag, cy + diag}; break;
    case DirectionType::DownRight: p1 = {cx - diag, cy - diag};  p2 = {cx + diag, cy + diag}; break;
    }
    Gdiplus::Pen pen(Gdiplus::Color(255, 37, 99, 235), 4.0f * scale);
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapArrowAnchor);
    g.DrawLine(&pen, p1, p2);
    const float r = 5.0f * scale;
    Gdiplus::SolidBrush startBr(Gdiplus::Color(255, 34, 197, 94));
    g.FillEllipse(&startBr, p1.X - r, p1.Y - r, r * 2.0f, r * 2.0f);
}

void DrawTapPreview(Gdiplus::Graphics& g, bool isDoubleTap, const Gdiplus::RectF& box, float scale) {
    const float cx = box.X + box.Width * 0.5f;
    const float cy = box.Y + box.Height * 0.5f;
    const float baseR = std::min(box.Width, box.Height) * 0.16f;
    Gdiplus::SolidBrush coreBr(Gdiplus::Color(255, 37, 99, 235));
    Gdiplus::Pen ring1(Gdiplus::Color(175, 59, 130, 246), 2.5f * scale);
    Gdiplus::Pen ring2(Gdiplus::Color(110, 96, 165, 250), 2.0f * scale);
    g.FillEllipse(&coreBr, cx - baseR * 0.55f, cy - baseR * 0.55f, baseR * 1.1f, baseR * 1.1f);
    g.DrawEllipse(&ring1, cx - baseR * 1.25f, cy - baseR * 1.25f, baseR * 2.5f, baseR * 2.5f);
    if (isDoubleTap) {
        g.DrawEllipse(&ring2, cx - baseR * 1.95f, cy - baseR * 1.95f, baseR * 3.9f, baseR * 3.9f);
        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font badgeF(&ff, 13.0f * scale, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush badgeBr(Gdiplus::Color(255, 37, 99, 235));
        g.DrawString(L"×2", -1, &badgeF, Gdiplus::PointF(cx + baseR * 1.1f, cy - baseR * 1.6f), &badgeBr);
    }
}

LRESULT ApplyChannelRowCustomDraw(NMLVCUSTOMDRAW* cd, TriggerChannel ch, bool darkMode) {
    if (!cd) {
        return CDRF_DODEFAULT;
    }
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
        return CDRF_NOTIFYITEMDRAW;
    }
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT ||
        cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
        if (darkMode) {
            switch (ch) {
            case TriggerChannel::Green:
                cd->clrTextBk = RGB(20, 48, 36);
                cd->clrText = RGB(134, 239, 172);
                break;
            case TriggerChannel::Yellow:
                cd->clrTextBk = RGB(56, 42, 18);
                cd->clrText = RGB(253, 224, 71);
                break;
            case TriggerChannel::Red:
                cd->clrTextBk = RGB(58, 25, 30);
                cd->clrText = RGB(252, 165, 165);
                break;
            case TriggerChannel::None:
                cd->clrTextBk = RGB(24, 34, 52);
                cd->clrText = RGB(226, 232, 240);
                break;
            }
        } else {
            switch (ch) {
            case TriggerChannel::Green:
                cd->clrTextBk = RGB(236, 253, 245);
                cd->clrText = RGB(20, 83, 45);
                break;
            case TriggerChannel::Yellow:
                cd->clrTextBk = RGB(255, 251, 235);
                cd->clrText = RGB(120, 53, 15);
                break;
            case TriggerChannel::Red:
                cd->clrTextBk = RGB(254, 242, 242);
                cd->clrText = RGB(127, 29, 29);
                break;
            case TriggerChannel::None:
                cd->clrTextBk = RGB(255, 255, 255);
                cd->clrText = RGB(30, 41, 59);
                break;
            }
        }
        return (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
            ? (CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT)
            : CDRF_NEWFONT;
    }
    return CDRF_DODEFAULT;
}

} // namespace touchkey
