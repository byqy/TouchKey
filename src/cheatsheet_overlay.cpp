#include "cheatsheet_overlay.h"
#include "action_executor.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <string>
#include <vector>

namespace touchkey {

namespace {

constexpr wchar_t kCheatSheetClass[] = L"TouchKey_CheatSheet_Overlay";

HWND g_overlayHwnd = nullptr;
bool g_overlayVisible = false;

std::wstring ToLowerAscii(const std::wstring& s) {
    std::wstring out = s;
    for (auto& ch : out) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return out;
}

Gdiplus::GraphicsPath* CreateRoundedRect(float x, float y, float w, float h, float r) {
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

LRESULT CALLBACK CheatSheetWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCHITTEST) {
        return HTTRANSPARENT;
    }
    if (msg == WM_MOUSEACTIVATE) {
        return MA_NOACTIVATE;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

std::vector<CheatSheetEntry> CollectActiveCheatSheetEntries(
    const AppConfig& config,
    const std::wstring& foregroundExeLower,
    std::wstring& outToggleHint) {
    const std::wstring fgLower = ToLowerAscii(foregroundExeLower);
    std::vector<CheatSheetEntry> appEntries;
    std::vector<CheatSheetEntry> globalEntries;

    std::wstring appToggleHint;
    std::wstring globalToggleHint;

    for (const auto& r : config.rules) {
        if (!r.enabled) {
            continue;
        }
        const bool isAppRule = !r.targetProcess.empty();
        if (isAppRule && ToLowerAscii(r.targetProcess) != fgLower) {
            continue;
        }

        CheatSheetEntry entry;
        entry.gestureText = RuleGestureDisplayText(r, true);
        entry.nameText = r.name;
        entry.actionText = RuleActionDisplayText(r);
        entry.appSpecific = isAppRule;

        if (r.actionType == ActionType::ToggleCheatSheet) {
            if (isAppRule && appToggleHint.empty()) {
                appToggleHint = entry.gestureText;
            } else if (!isAppRule && globalToggleHint.empty()) {
                globalToggleHint = entry.gestureText;
            }
        }

        // Full cheat-sheet only displays non-color-channel (direct-touch / edge) rules.
        if (r.triggerChannel != TriggerChannel::None) {
            continue;
        }

        if (isAppRule) {
            appEntries.push_back(std::move(entry));
        } else {
            globalEntries.push_back(std::move(entry));
        }
    }

    if (!appToggleHint.empty()) {
        outToggleHint = appToggleHint;
    } else if (!globalToggleHint.empty()) {
        outToggleHint = globalToggleHint;
    } else {
        outToggleHint = L"托盘菜单 / 设置按钮";
    }

    appEntries.insert(appEntries.end(),
                      std::make_move_iterator(globalEntries.begin()),
                      std::make_move_iterator(globalEntries.end()));
    return appEntries;
}

std::vector<CheatSheetEntry> CollectChannelCheatSheetEntries(
    const AppConfig& config,
    const std::wstring& foregroundExeLower,
    TriggerChannel channel) {
    const std::wstring fgLower = ToLowerAscii(foregroundExeLower);
    std::vector<CheatSheetEntry> appEntries;
    std::vector<CheatSheetEntry> globalEntries;

    for (const auto& r : config.rules) {
        if (!r.enabled || r.triggerChannel != channel) {
            continue;
        }
        const bool isAppRule = !r.targetProcess.empty();
        if (isAppRule && ToLowerAscii(r.targetProcess) != fgLower) {
            continue;
        }

        CheatSheetEntry entry;
        entry.gestureText = RuleGestureDisplayText(r, false);
        entry.nameText = r.name;
        entry.actionText = RuleActionDisplayText(r);
        entry.appSpecific = isAppRule;

        if (isAppRule) {
            appEntries.push_back(std::move(entry));
        } else {
            globalEntries.push_back(std::move(entry));
        }
    }

    appEntries.insert(appEntries.end(),
                      std::make_move_iterator(globalEntries.begin()),
                      std::make_move_iterator(globalEntries.end()));
    return appEntries;
}

bool InitCheatSheetOverlay(HINSTANCE hInstance) {
    if (g_overlayHwnd) {
        return true;
    }
    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = CheatSheetWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kCheatSheetClass;
    RegisterClassExW(&wc);

    g_overlayHwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kCheatSheetClass,
        L"",
        WS_POPUP,
        0, 0, 10, 10,
        nullptr, nullptr, hInstance, nullptr);
    g_overlayVisible = false;
    return g_overlayHwnd != nullptr;
}

bool IsCheatSheetOverlayVisible() {
    return g_overlayVisible && g_overlayHwnd && IsWindowVisible(g_overlayHwnd);
}

void RenderCheatSheetOverlay(const AppConfig& config, const std::wstring& foregroundExeLower) {
    if (!g_overlayHwnd) {
        return;
    }

    std::wstring toggleHint;
    const std::vector<CheatSheetEntry> entries =
        CollectActiveCheatSheetEntries(config, foregroundExeLower, toggleHint);

    const UINT dpi = GetDpiForSystem();
    const float sc = static_cast<float>(dpi) / 96.0f;
    const int screenW = std::max(640, GetSystemMetrics(SM_CXSCREEN));
    const int screenH = std::max(480, GetSystemMetrics(SM_CYSCREEN));

    const bool twoCol = (entries.size() > 8);
    const float padX = 26.0f * sc;
    const float headerH = 58.0f * sc;
    const float footerH = 38.0f * sc;
    const float rowH = 38.0f * sc;
    const float colGap = 24.0f * sc;

    const float maxCardH = static_cast<float>(screenH) * 0.80f;
    const int maxRowsPerCol = std::max(4, static_cast<int>(std::floor((maxCardH - headerH - footerH - 20.0f * sc) / rowH)));
    const int cols = twoCol ? 2 : 1;
    const int capacity = cols * maxRowsPerCol;
    const int shownCount = std::min<int>(static_cast<int>(entries.size()), capacity);
    const int overflowCount = std::max(0, static_cast<int>(entries.size()) - shownCount);
    const int rows = std::max(1, (shownCount == 0) ? 1 : ((shownCount + cols - 1) / cols));

    const float colW = twoCol ? (440.0f * sc) : (520.0f * sc);
    const float desiredW = padX * 2.0f + colW * static_cast<float>(cols) + (twoCol ? colGap : 0.0f);
    const int width = std::min(static_cast<int>(std::ceil(desiredW)), static_cast<int>(screenW * 0.92f));
    const float actualColW = (static_cast<float>(width) - padX * 2.0f - (twoCol ? colGap : 0.0f)) / static_cast<float>(cols);

    const float extraOverflowH = (overflowCount > 0) ? (26.0f * sc) : 0.0f;
    const int height = std::min(static_cast<int>(std::ceil(headerH + static_cast<float>(rows) * rowH + extraOverflowH + footerH + 14.0f * sc)),
                                static_cast<int>(screenH * 0.88f));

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

        // Main frosted-glass card
        Gdiplus::GraphicsPath* card = CreateRoundedRect(1.5f, 1.5f, static_cast<float>(width) - 3.0f,
                                                        static_cast<float>(height) - 3.0f, 16.0f * sc);
        Gdiplus::SolidBrush bgBrush(Gdiplus::Color(135, 16, 20, 30));
        g.FillPath(&bgBrush, card);
        Gdiplus::Pen borderPen(Gdiplus::Color(145, 96, 165, 250), 1.5f * sc);
        g.DrawPath(&borderPen, card);
        delete card;

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font titleFont(&ff, 16.5f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font tagFont(&ff, 11.5f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font gestureFont(&ff, 12.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font rowFont(&ff, 12.5f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font footFont(&ff, 11.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat leftSf;
        leftSf.SetAlignment(Gdiplus::StringAlignmentNear);
        leftSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        leftSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        leftSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat rightSf;
        rightSf.SetAlignment(Gdiplus::StringAlignmentFar);
        rightSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        rightSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        rightSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        Gdiplus::StringFormat centerSf;
        centerSf.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        centerSf.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        centerSf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        // Header
        Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 241, 245, 249));
        g.DrawString(L"TouchKey 手势速查", -1, &titleFont,
                     Gdiplus::RectF(padX, 0.0f, 185.0f * sc, headerH), &leftSf, &titleBrush);

        const std::wstring fgLabel = foregroundExeLower.empty() ? L"全局" : (L"当前: " + foregroundExeLower);
        Gdiplus::GraphicsPath* fgPill = CreateRoundedRect(padX + 178.0f * sc, 16.0f * sc, 150.0f * sc, 26.0f * sc, 13.0f * sc);
        Gdiplus::SolidBrush fgPillBg(Gdiplus::Color(60, 148, 163, 184));
        g.FillPath(&fgPillBg, fgPill);
        delete fgPill;
        Gdiplus::SolidBrush fgBrush(Gdiplus::Color(255, 203, 213, 225));
        g.DrawString(fgLabel.c_str(), -1, &tagFont,
                     Gdiplus::RectF(padX + 186.0f * sc, 16.0f * sc, 134.0f * sc, 26.0f * sc), &centerSf, &fgBrush);

        const std::wstring hideHint = L"再次 " + toggleHint + L" 隐藏";
        Gdiplus::SolidBrush hintBrush(Gdiplus::Color(255, 147, 197, 253));
        const float hintLeft = padX + 336.0f * sc;
        g.DrawString(hideHint.c_str(), -1, &tagFont,
                     Gdiplus::RectF(hintLeft, 0.0f, std::max(80.0f * sc, static_cast<float>(width) - padX - hintLeft), headerH),
                     &rightSf, &hintBrush);

        // Header divider
        Gdiplus::Pen divPen(Gdiplus::Color(70, 148, 163, 184), 1.0f);
        g.DrawLine(&divPen, padX, headerH, static_cast<float>(width) - padX, headerH);

        // Body rows
        const float bodyTop = headerH + 8.0f * sc;
        if (entries.empty()) {
            Gdiplus::SolidBrush emptyBrush(Gdiplus::Color(255, 203, 213, 225));
            g.DrawString(L"当前没有免按直触手势 · 按住悬浮条绿/黄/红键并向左或向右推可查看对应颜色手势", -1, &rowFont,
                         Gdiplus::RectF(padX, bodyTop, static_cast<float>(width) - padX * 2.0f, rowH),
                         &centerSf, &emptyBrush);
        } else {
            const float pillW = std::min(156.0f * sc, actualColW * 0.34f);
            const float pillH = 26.0f * sc;
            Gdiplus::SolidBrush pillFill(Gdiplus::Color(105, 37, 99, 235));
            Gdiplus::Pen pillBorder(Gdiplus::Color(120, 96, 165, 250), 1.0f);
            Gdiplus::SolidBrush pillText(Gdiplus::Color(255, 219, 234, 254));
            Gdiplus::SolidBrush nameText(Gdiplus::Color(255, 241, 245, 249));
            Gdiplus::SolidBrush actText(Gdiplus::Color(255, 148, 163, 184));
            Gdiplus::SolidBrush appBadgeFill(Gdiplus::Color(70, 16, 185, 129));
            Gdiplus::SolidBrush appBadgeText(Gdiplus::Color(255, 110, 231, 183));
            Gdiplus::SolidBrush rowAltBg(Gdiplus::Color(14, 255, 255, 255));

            const float colGapSmall = 10.0f * sc;
            const float nameW = std::clamp((actualColW - pillW - colGapSmall * 2.0f) * 0.44f, 84.0f * sc, 150.0f * sc);

            for (int i = 0; i < shownCount; ++i) {
                const auto& e = entries[static_cast<size_t>(i)];
                const int col = twoCol ? (i / rows) : 0;
                const int row = twoCol ? (i % rows) : i;

                const float rx = padX + static_cast<float>(col) * (actualColW + colGap);
                const float ry = bodyTop + static_cast<float>(row) * rowH;

                if (row % 2 == 1) {
                    Gdiplus::GraphicsPath* bg = CreateRoundedRect(rx - 4.0f * sc, ry + 2.0f * sc,
                                                                  actualColW + 8.0f * sc, rowH - 4.0f * sc, 6.0f * sc);
                    g.FillPath(&rowAltBg, bg);
                    delete bg;
                }

                // Gesture pill badge (left-aligned inside pill so finger counts align vertically)
                const float py = ry + (rowH - pillH) * 0.5f;
                Gdiplus::GraphicsPath* pill = CreateRoundedRect(rx, py, pillW, pillH, 8.0f * sc);
                g.FillPath(&pillFill, pill);
                g.DrawPath(&pillBorder, pill);
                delete pill;

                g.DrawString(e.gestureText.c_str(), -1, &gestureFont,
                             Gdiplus::RectF(rx + 10.0f * sc, py, pillW - 14.0f * sc, pillH),
                             &leftSf, &pillText);

                float rightLimit = rx + actualColW;
                if (e.appSpecific) {
                    const float bw = 42.0f * sc;
                    const float bh = 20.0f * sc;
                    const float bx = rightLimit - bw;
                    const float by = ry + (rowH - bh) * 0.5f;
                    Gdiplus::GraphicsPath* badge = CreateRoundedRect(bx, by, bw, bh, 6.0f * sc);
                    g.FillPath(&appBadgeFill, badge);
                    delete badge;
                    g.DrawString(L"专属", -1, &footFont,
                                 Gdiplus::RectF(bx, by, bw, bh), &centerSf, &appBadgeText);
                    rightLimit = bx - 6.0f * sc;
                }

                const float nameX = rx + pillW + colGapSmall;
                g.DrawString(e.nameText.c_str(), -1, &rowFont,
                             Gdiplus::RectF(nameX, ry, nameW, rowH),
                             &leftSf, &nameText);

                const float actX = nameX + nameW + colGapSmall;
                if (rightLimit > actX + 16.0f * sc) {
                    g.DrawString(e.actionText.c_str(), -1, &rowFont,
                                 Gdiplus::RectF(actX, ry, rightLimit - actX, rowH),
                                 &leftSf, &actText);
                }
            }

            if (twoCol) {
                const float divX = padX + actualColW + colGap * 0.5f;
                g.DrawLine(&divPen, divX, bodyTop + 4.0f * sc,
                           divX, bodyTop + static_cast<float>(rows) * rowH - 4.0f * sc);
            }
        }

        if (overflowCount > 0) {
            const float ovY = bodyTop + static_cast<float>(rows) * rowH;
            const std::wstring ovText = L"… 还有 " + std::to_wstring(overflowCount) + L" 条规则（打开 TouchKey 设置查看全部）";
            Gdiplus::SolidBrush ovBrush(Gdiplus::Color(255, 148, 163, 184));
            g.DrawString(ovText.c_str(), -1, &footFont,
                         Gdiplus::RectF(padX, ovY, static_cast<float>(width) - padX * 2.0f, 24.0f * sc),
                         &centerSf, &ovBrush);
        }

        // Footer divider & text
        const float footTop = static_cast<float>(height) - footerH;
        g.DrawLine(&divPen, padX, footTop, static_cast<float>(width) - padX, footTop);
        const std::wstring footer = L"免按直触手势共 " + std::to_wstring(entries.size()) +
                                    L" 条  ·  按住悬浮条绿/黄/红键并向左/右推可查看对应颜色手势";
        Gdiplus::SolidBrush footBrush(Gdiplus::Color(255, 148, 163, 184));
        g.DrawString(footer.c_str(), -1, &footFont,
                     Gdiplus::RectF(padX, footTop, static_cast<float>(width) - padX * 2.0f, footerH),
                     &centerSf, &footBrush);
    }

    POINT dstPos = {(screenW - width) / 2, (screenH - height) / 2};
    POINT srcPos = {0, 0};
    SIZE wndSize = {width, height};
    BLENDFUNCTION bf = {};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 235;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(g_overlayHwnd, screenDc, &dstPos, &wndSize, memDc, &srcPos, 0, &bf, ULW_ALPHA);
    ShowWindow(g_overlayHwnd, SW_SHOWNOACTIVATE);
    g_overlayVisible = true;

    SelectObject(memDc, oldBmp);
    DeleteObject(dib);
    DeleteDC(memDc);
    ReleaseDC(nullptr, screenDc);
}

void ToggleCheatSheetOverlay(const AppConfig& config, const std::wstring& foregroundExeLower) {
    if (!g_overlayHwnd) {
        return;
    }
    if (IsCheatSheetOverlayVisible()) {
        ShowWindow(g_overlayHwnd, SW_HIDE);
        g_overlayVisible = false;
    } else {
        RenderCheatSheetOverlay(config, foregroundExeLower);
    }
}

void RefreshCheatSheetOverlayIfVisible(const AppConfig& config, const std::wstring& foregroundExeLower) {
    if (IsCheatSheetOverlayVisible()) {
        RenderCheatSheetOverlay(config, foregroundExeLower);
    }
}

void DestroyCheatSheetOverlay() {
    if (g_overlayHwnd) {
        DestroyWindow(g_overlayHwnd);
        g_overlayHwnd = nullptr;
    }
    g_overlayVisible = false;
}

} // namespace touchkey
