#include "settings_window.h"
#include "action_executor.h"
#include "autostart.h"
#include "config.h"
#include "presets.h"
#include "tray_and_toast.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objidl.h>
#include <gdiplus.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <dwmapi.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

namespace touchkey {

namespace {

constexpr wchar_t kSettingsClass[] = L"TouchKey_Settings_Window";
constexpr wchar_t kDiagCanvasClass[] = L"TouchKey_Diag_Canvas";
constexpr wchar_t kScopeTabsClass[] = L"TouchKey_ScopeTabs_Bar";
constexpr wchar_t kEditorClass[] = L"TouchKey_RuleEditor_Window";
constexpr wchar_t kRecordCanvasClass[] = L"TouchKey_Record_Canvas";
constexpr wchar_t kSysGesturesClass[] = L"TouchKey_SysGestures_Window";
constexpr wchar_t kPresetsDialogClass[] = L"TouchKey_Presets_Window";

// Main settings control IDs
enum {
    IDC_CHK_ENABLED = 1001,
    IDC_CHK_TOAST = 1002,
    IDC_CHK_AUTOSTART = 1003,
    IDC_BTN_ELEVATE = 1004,
    IDC_BTN_TOUCH_SETTINGS = 1005,
    IDC_CMB_SENSITIVITY = 1006,
    IDC_LV_RULES = 1007,
    IDC_BTN_ADD = 1008,
    IDC_BTN_EDIT = 1009,
    IDC_BTN_DELETE = 1010,
    IDC_BTN_TEST = 1011,
    IDC_DIAG_CANVAS = 1012,
    IDC_BTN_ADD_MOBILE = 1013,
    IDC_BTN_CHEATSHEET = 1014,
    IDC_BTN_EXIT = 1015,
    IDC_CHK_TRIGGER_BAR = 1016,
    IDC_SCOPE_TABS = 1017,
    IDC_LBL_RULES_HINT = 1018,
};

// Rule editor control IDs
enum {
    IDE_NAME = 2001,
    IDE_FINGER_1 = 2002,
    IDE_FINGER_2 = 2003,
    IDE_FINGER_3 = 2004,
    IDE_FINGER_4 = 2005,
    IDE_KIND_DIR = 2006,
    IDE_KIND_BUILTIN = 2007,
    IDE_KIND_CUSTOM = 2008,
    IDE_KIND_TAP = 2009,
    IDE_KIND_DOUBLETAP = 2039,
    IDE_CMB_DIR = 2010,
    IDE_CMB_BUILTIN = 2011,
    IDE_BTN_CLEAR_REC = 2013,
    IDE_REC_CANVAS = 2014,
    IDE_REC_INFO = 2015,
    IDE_SCOPE_GLOBAL = 2016,
    IDE_SCOPE_APP = 2017,
    IDE_CMB_PROCESS = 2018,
    IDE_BTN_REFRESH_PROC = 2019,
    IDE_CMB_ACTION = 2020,
    IDE_CHK_CTRL = 2021,
    IDE_CHK_ALT = 2022,
    IDE_CHK_SHIFT = 2023,
    IDE_CHK_WIN = 2024,
    IDE_CMB_VK = 2025,
    IDE_LBL_HK_PREVIEW = 2026,
    IDE_EDT_CMD_PATH = 2027,
    IDE_BTN_BROWSE = 2028,
    IDE_EDT_CMD_ARGS = 2029,
    IDE_BTN_SAVE = 2030,
    IDE_BTN_CANCEL = 2031,
    IDE_LBL_QUICK_HK = 2032,
    IDE_CMB_QUICK_HK = 2033,
    IDE_CH_NONE = 2034,
    IDE_CH_GREEN = 2035,
    IDE_CH_YELLOW = 2036,
    IDE_CH_RED = 2037,
    IDE_CHK_REVERSE = 2038,
};

// Common presets picker dialog IDs
enum {
    IDPR_LV_PRESETS = 5001,
    IDPR_BTN_SEL_ALL_COLORS = 5002,
    IDPR_BTN_SEL_GREEN = 5003,
    IDPR_BTN_SEL_YELLOW = 5004,
    IDPR_BTN_SEL_RED = 5005,
    IDPR_BTN_CLEAR = 5007,
    IDPR_BTN_ADD_SELECTED = 5008,
    IDPR_BTN_CANCEL = 5009,
};

// System gesture guide dialog IDs
enum {
    IDSG_BTN_OPEN_SETTINGS = 4001,
    IDSG_BTN_CLOSE = 4002,
};

struct ScopeTabItem {
    std::wstring key;   // L"__ALL__", L"" (global), or lowercase process exe
    std::wstring label;
    RECT rc = {};
};

constexpr wchar_t kDefaultRulesHint[] =
    L"提示：左侧滑选复选框；长按行或拖右侧 ≡ 调序；开关可点按或横滑";
constexpr UINT_PTR kRowDragHoldTimerId = 7101;
constexpr UINT_PTR kRowDragScrollTimerId = 7102;
constexpr UINT kRowDragHoldMs = 260;

enum class RowTouchMode {
    None,
    Armed,
    TouchScrolling,
    Dragging,
};

struct SettingsUiState {
    AppContext* ctx = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    HFONT fontSmall = nullptr;
    HBRUSH bgCardBrush = nullptr;
    UINT dpi = 96;
    bool updatingList = false;

    RECT topCardRc = {};
    RECT leftCardRc = {};

    HWND chkEnabled = nullptr;
    HWND chkToast = nullptr;
    HWND chkAutostart = nullptr;
    HWND chkTriggerBar = nullptr;
    HWND btnElevate = nullptr;
    HWND btnCheatSheet = nullptr;
    HWND btnTouchSettings = nullptr;
    HWND btnExit = nullptr;
    HWND lblSens = nullptr;
    HWND cmbSens = nullptr;
    HWND scopeTabsHwnd = nullptr;
    HWND lblRulesHint = nullptr;
    HWND lvRules = nullptr;
    HIMAGELIST rowHeightImgList = nullptr;
    HWND btnAdd = nullptr;
    HWND btnAddMobile = nullptr;
    HWND btnEdit = nullptr;
    HWND btnDelete = nullptr;
    HWND btnTest = nullptr;
    HWND diagCanvas = nullptr;

    // Scope filter tabs & displayed row -> config.rules index mapping
    std::wstring activeScopeKey = L"__ALL__";
    std::vector<ScopeTabItem> scopeTabs;
    std::vector<size_t> displayedRuleIndices;
    int scopeScrollX = 0;
    int scopeMaxScrollX = 0;
    bool scopeDragging = false;
    bool scopeMoved = false;
    int scopeDragStartX = 0;
    int scopeDragStartScroll = 0;

    // Rules ListView swipe-select, inline toggle switch & long-press drag-reorder state
    bool swipeSelecting = false;
    bool swipeUsingPointer = false;
    UINT32 swipePointerId = 0;
    bool swipeTargetCheck = true;
    int swipeLastRow = -1;

    bool switchDragging = false;
    bool switchUsingPointer = false;
    UINT32 switchPointerId = 0;
    int switchRow = -1;
    int switchDownX = 0;
    bool switchDragged = false;

    RowTouchMode rowTouchMode = RowTouchMode::None;
    bool dragUsingPointer = false;
    UINT32 dragPointerId = 0;
    int dragRow = -1;
    int dragDropBefore = -1;
    POINT dragDownPt = {};
    int dragLastY = 0;
    int rowScrollAccumY = 0;
    int lastTapRow = -1;
    ULONGLONG lastTapMs = 0;
    POINT lastTapPt = {};
    ULONGLONG lastPointerMsgMs = 0;
    ULONGLONG dragDownMs = 0;
    ULONGLONG lastDiagRepaintMs = 0;
    std::wstring lastDiagRenderedText;
};

struct EditorState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    UINT dpi = 96;

    bool isEdit = false;
    int editIndex = -1;
    bool saved = false;
    bool closed = false;
    GestureRule draft;

    // Recording canvas state
    bool mouseDrawing = false;
    std::vector<Point2D> activeMouseStroke;
    std::vector<Point2D> recordedPreview;
    std::vector<Point2D> liveRawPreview;
    int liveRawFingerCount = 0;

    // Controls
    HWND edtName = nullptr;
    HWND rdoChNone = nullptr, rdoChGreen = nullptr, rdoChYellow = nullptr, rdoChRed = nullptr;
    HWND rdoF1 = nullptr, rdoF2 = nullptr, rdoF3 = nullptr, rdoF4 = nullptr;
    HWND rdoKindDir = nullptr, rdoKindBuiltin = nullptr, rdoKindCustom = nullptr;
    HWND rdoKindTap = nullptr, rdoKindDoubleTap = nullptr;
    HWND cmbDir = nullptr;
    HWND cmbBuiltin = nullptr;
    HWND chkReverse = nullptr;
    HWND btnClearRec = nullptr;
    HWND recCanvas = nullptr;
    HWND lblRecInfo = nullptr;
    HWND rdoScopeGlobal = nullptr, rdoScopeApp = nullptr;
    HWND cmbProc = nullptr;
    HWND btnRefreshProc = nullptr;
    HWND cmbAction = nullptr;
    HWND lblQuickHk = nullptr, cmbQuickHk = nullptr;
    HWND chkCtrl = nullptr, chkAlt = nullptr, chkShift = nullptr, chkWin = nullptr;
    HWND cmbVk = nullptr;
    HWND lblHkPreview = nullptr;
    HWND lblCmdPath = nullptr, edtCmdPath = nullptr, btnBrowse = nullptr;
    HWND lblCmdArgs = nullptr, edtCmdArgs = nullptr;
    HWND btnSave = nullptr, btnCancel = nullptr;
};

SettingsUiState* g_settingsState = nullptr;
EditorState* g_activeEditor = nullptr;

int Dpi(UINT dpi, int val) {
    return MulDiv(val, static_cast<int>(dpi), 96);
}

HFONT CreateUiFont(UINT dpi, int ptHeight, int weight) {
    return CreateFontW(-MulDiv(ptHeight, static_cast<int>(dpi), 72), 0, 0, 0, weight,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                       L"Microsoft YaHei UI");
}

void ApplyFont(HWND hwnd, HFONT font) {
    if (hwnd && font) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
}

std::wstring GetWindowTextStr(HWND hwnd) {
    if (!hwnd) return {};
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hwnd, s.data(), len + 1);
    return s;
}

std::wstring ToLowerTrim(const std::wstring& s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == L' ' || s[start] == L'\t' || s[start] == L'\r' || s[start] == L'\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == L' ' || s[end - 1] == L'\t' || s[end - 1] == L'\r' || s[end - 1] == L'\n')) {
        --end;
    }
    std::wstring out = s.substr(start, end - start);
    for (auto& ch : out) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return out;
}

// Helper to draw a normalized or [0,1]-range stroke centered cleanly in a GDI+ box.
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

// ---------- Diagnostic Canvas Window Proc ----------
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
        const float sc = static_cast<float>(dpi) / 96.0f;

        {
            Gdiplus::Graphics g(memDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            g.Clear(Gdiplus::Color(255, 243, 246, 250));

            // Matching Fluent rounded white card container
            const float cardR = 10.0f * sc;
            Gdiplus::GraphicsPath cardPath;
            const float cwF = static_cast<float>(w) - 1.0f;
            const float chF = static_cast<float>(h) - 1.0f;
            const float d = cardR * 2.0f;
            cardPath.AddArc(0.0f, 0.0f, d, d, 180.0f, 90.0f);
            cardPath.AddArc(cwF - d, 0.0f, d, d, 270.0f, 90.0f);
            cardPath.AddArc(cwF - d, chF - d, d, d, 0.0f, 90.0f);
            cardPath.AddArc(0.0f, chF - d, d, d, 90.0f, 90.0f);
            cardPath.CloseFigure();

            Gdiplus::SolidBrush cardBg(Gdiplus::Color(255, 255, 255, 255));
            g.FillPath(&cardBg, &cardPath);

            // Light grid clipped inside the rounded card
            g.SetClip(&cardPath);
            Gdiplus::Pen gridPen(Gdiplus::Color(90, 203, 213, 225), 1.0f);
            const int step = std::max(24, static_cast<int>(36.0f * sc));
            for (int x = step; x < w; x += step) {
                g.DrawLine(&gridPen, x, 0, x, h);
            }
            for (int y = step; y < h; y += step) {
                g.DrawLine(&gridPen, 0, y, w, y);
            }
            g.ResetClip();

            Gdiplus::Pen borderPen(Gdiplus::Color(255, 226, 232, 240), 1.0f);
            g.DrawPath(&borderPen, &cardPath);

            if (g_settingsState && g_settingsState->ctx) {
                AppContext* ctx = g_settingsState->ctx;
                const Gdiplus::RectF padBox(12.0f * sc, 48.0f * sc,
                                            std::max(10.0f, static_cast<float>(w) - 24.0f * sc),
                                            std::max(10.0f, static_cast<float>(h) - 122.0f * sc));

                const float screenW = static_cast<float>(std::max(1, GetSystemMetrics(SM_CXSCREEN)));
                const float screenH = static_cast<float>(std::max(1, GetSystemMetrics(SM_CYSCREEN)));
                const float aspect = screenW / screenH;

                auto mapContactToCanvas = [&](float cx, float cy) -> Gdiplus::PointF {
                    const float nx = std::clamp(cx / aspect, 0.0f, 1.0f);
                    const float ny = std::clamp(cy, 0.0f, 1.0f);
                    return Gdiplus::PointF(padBox.X + nx * padBox.Width, padBox.Y + ny * padBox.Height);
                };

                // Last completed stroke (faded)
                if (ctx->lastStroke.size() >= 2) {
                    const Gdiplus::Color col = ctx->lastMatched
                        ? Gdiplus::Color(180, 16, 185, 129)
                        : Gdiplus::Color(170, 100, 116, 139);
                    DrawFittedPolyline(g, ctx->lastStroke, padBox, col, 3.0f * sc, true);
                }

                // Live centroid trajectory
                if (ctx->liveCentroid.size() >= 2) {
                    std::vector<Gdiplus::PointF> pts;
                    pts.reserve(ctx->liveCentroid.size());
                    for (const auto& p : ctx->liveCentroid) {
                        pts.push_back(mapContactToCanvas(p.x, p.y));
                    }
                    Gdiplus::Pen livePen(Gdiplus::Color(255, 37, 99, 235), 3.5f * sc);
                    livePen.SetStartCap(Gdiplus::LineCapRound);
                    livePen.SetEndCap(Gdiplus::LineCapRound);
                    livePen.SetLineJoin(Gdiplus::LineJoinRound);
                    g.DrawLines(&livePen, pts.data(), static_cast<INT>(pts.size()));
                }

                // Live touch contact circles
                for (size_t i = 0; i < ctx->liveContacts.size(); ++i) {
                    const auto pt = mapContactToCanvas(ctx->liveContacts[i].x, ctx->liveContacts[i].y);
                    const float r = 10.0f * sc;
                    Gdiplus::SolidBrush fill(Gdiplus::Color(120, 59, 130, 246));
                    Gdiplus::Pen ring(Gdiplus::Color(255, 29, 78, 216), 2.0f * sc);
                    g.FillEllipse(&fill, pt.X - r, pt.Y - r, r * 2.0f, r * 2.0f);
                    g.DrawEllipse(&ring, pt.X - r, pt.Y - r, r * 2.0f, r * 2.0f);
                }

                Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                Gdiplus::Font titleFont(&ff, 13.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font textFont(&ff, 12.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::Font tipFont(&ff, 11.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

                // Header bar
                Gdiplus::SolidBrush hdrBg(Gdiplus::Color(255, 241, 245, 249));
                g.FillRectangle(&hdrBg, 1.0f, 1.0f, static_cast<float>(w - 2), 40.0f * sc);
                g.DrawLine(&borderPen, 0.0f, 41.0f * sc, static_cast<float>(w), 41.0f * sc);

                Gdiplus::SolidBrush titleBrush(Gdiplus::Color(255, 15, 23, 42));
                std::wstring hdrText = L"实时触控诊断画布   ·   当前触点: " +
                                       std::to_wstring(ctx->liveContacts.size());
                g.DrawString(hdrText.c_str(), -1, &titleFont,
                             Gdiplus::PointF(12.0f * sc, 11.0f * sc), &titleBrush);

                // Footer status box
                const float footTop = static_cast<float>(h) - 68.0f * sc;
                Gdiplus::SolidBrush footBg(Gdiplus::Color(255, 241, 245, 249));
                g.FillRectangle(&footBg, 1.0f, footTop, static_cast<float>(w - 2), 67.0f * sc);
                g.DrawLine(&borderPen, 0.0f, footTop, static_cast<float>(w), footTop);

                const std::wstring line1 = L"触屏状态: " + ctx->hidParser.LastDeviceSummary() +
                                           (ctx->isElevated ? L"   [管理员]" : L"   [普通权限]");
                const std::wstring line2 = L"最近识别: " + ctx->lastDiagnosticText;

                Gdiplus::SolidBrush mutedBrush(Gdiplus::Color(255, 71, 85, 105));
                Gdiplus::SolidBrush statusBrush(ctx->lastMatched
                                                    ? Gdiplus::Color(255, 5, 150, 105)
                                                    : Gdiplus::Color(255, 30, 41, 59));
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
                    std::wstring hint = L"支持悬浮三色单指与 2/3/4 指手势\n在此实时显示触点、轨迹与匹配分数";
                    g.DrawString(hint.c_str(), -1, &textFont, padBox, &cf, &hintBrush);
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

// ---------- Rule Editor Recording / Preview Canvas ----------
void UpdateEditorRecInfo(EditorState* es) {
    if (!es || !es->lblRecInfo) return;
    if (SendMessageW(es->rdoKindDir, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        SetWindowTextW(es->lblRecInfo, L"当前预览：方向滑动手势（支持正交 4 向与 45° 斜向；绿点起 / 箭头方向）");
    } else if (SendMessageW(es->rdoKindBuiltin, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        const bool isRev = (es->chkReverse && SendMessageW(es->chkReverse, BM_GETCHECK, 0, 0) == BST_CHECKED);
        SetWindowTextW(es->lblRecInfo, isRev
            ? L"当前预览：内置图形反向模板（绿点起手，红点收尾）"
            : L"当前预览：内置图形模板（绿点起手，红点收尾）");
    } else if (SendMessageW(es->rdoKindTap, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        SetWindowTextW(es->lblRecInfo,
                       L"当前预览：单击轻点（动作选鼠标点击时，直接点击手指轻点处；同通道若有双击会等待约 280ms 区分）");
    } else if (SendMessageW(es->rdoKindDoubleTap, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        SetWindowTextW(es->lblRecInfo,
                       L"当前预览：连续轻点两下（动作选鼠标点击时，直接点击第二次轻点的位置）");
    } else {
        if (es->recordedPreview.size() >= 8) {
            SetWindowTextW(es->lblRecInfo,
                           (L"已录制 " + std::to_wstring(es->recordedPreview.size()) +
                            L" 个采样点（可直接重画覆盖）").c_str());
        } else {
            SetWindowTextW(es->lblRecInfo,
                           L"请用当前选择的手指数在屏幕划动，或在此框内拖动鼠标/单指录制");
        }
    }
}

void UpdateEditorVisibilityAndPreview(EditorState* es) {
    if (!es) return;
    const bool hasChannel = (SendMessageW(es->rdoChNone, BM_GETCHECK, 0, 0) != BST_CHECKED);
    if (es->rdoF1) {
        SetWindowTextW(es->rdoF1, L"1 指");
        EnableWindow(es->rdoF1, hasChannel ? TRUE : FALSE);
        if (!hasChannel && SendMessageW(es->rdoF1, BM_GETCHECK, 0, 0) == BST_CHECKED) {
            SendMessageW(es->rdoF1, BM_SETCHECK, BST_UNCHECKED, 0);
            SendMessageW(es->rdoF2, BM_SETCHECK, BST_CHECKED, 0);
        }
    }

    const bool isDir = SendMessageW(es->rdoKindDir, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool isBuiltin = SendMessageW(es->rdoKindBuiltin, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool isCustom = SendMessageW(es->rdoKindCustom, BM_GETCHECK, 0, 0) == BST_CHECKED;

    ShowWindow(es->cmbDir, isDir ? SW_SHOW : SW_HIDE);
    ShowWindow(es->cmbBuiltin, isBuiltin ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkReverse, isBuiltin ? SW_SHOW : SW_HIDE);
    if (isBuiltin && es->chkReverse) {
        const int sIdx = std::clamp<int>(static_cast<int>(SendMessageW(es->cmbBuiltin, CB_GETCURSEL, 0, 0)), 0, kBuiltinShapeCount - 1);
        const bool reversible = IsBuiltinShapeReversible(static_cast<BuiltinShapeType>(sIdx));
        if (!reversible) {
            SendMessageW(es->chkReverse, BM_SETCHECK, BST_UNCHECKED, 0);
            EnableWindow(es->chkReverse, FALSE);
        } else {
            EnableWindow(es->chkReverse, TRUE);
        }
    }
    ShowWindow(es->btnClearRec, isCustom ? SW_SHOW : SW_HIDE);

    const bool isAppScope = SendMessageW(es->rdoScopeApp, BM_GETCHECK, 0, 0) == BST_CHECKED;
    EnableWindow(es->cmbProc, isAppScope);
    EnableWindow(es->btnRefreshProc, isAppScope);

    const int actIdx = static_cast<int>(SendMessageW(es->cmbAction, CB_GETCURSEL, 0, 0));
    const bool isHotkey = (actIdx == static_cast<int>(ActionType::Hotkey));
    const bool isCmd = (actIdx == static_cast<int>(ActionType::RunCommand));

    ShowWindow(es->lblQuickHk, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->cmbQuickHk, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkCtrl, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkAlt, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkShift, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkWin, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->cmbVk, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->lblHkPreview, isHotkey ? SW_SHOW : SW_HIDE);

    ShowWindow(es->lblCmdPath, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->edtCmdPath, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->btnBrowse, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->lblCmdArgs, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->edtCmdArgs, isCmd ? SW_SHOW : SW_HIDE);

    // Hotkey preview text
    if (isHotkey) {
        HotkeySpec hk;
        hk.ctrl = SendMessageW(es->chkCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED;
        hk.alt = SendMessageW(es->chkAlt, BM_GETCHECK, 0, 0) == BST_CHECKED;
        hk.shift = SendMessageW(es->chkShift, BM_GETCHECK, 0, 0) == BST_CHECKED;
        hk.win = SendMessageW(es->chkWin, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const int vkIdx = static_cast<int>(SendMessageW(es->cmbVk, CB_GETCURSEL, 0, 0));
        const auto& catalog = GetVirtualKeyCatalog();
        if (vkIdx >= 0 && static_cast<size_t>(vkIdx) < catalog.size()) {
            hk.vk = catalog[static_cast<size_t>(vkIdx)].vk;
        }
        SetWindowTextW(es->lblHkPreview, (L"预览: " + FormatHotkeyText(hk)).c_str());
    }

    UpdateEditorRecInfo(es);
    if (es->recCanvas) {
        InvalidateRect(es->recCanvas, nullptr, FALSE);
    }
}

void PopulateProcessCombo(EditorState* es, const std::wstring& keepText) {
    if (!es || !es->cmbProc) return;
    SendMessageW(es->cmbProc, CB_RESETCONTENT, 0, 0);
    const auto procs = EnumerateRunningUserProcesses();
    for (const auto& p : procs) {
        SendMessageW(es->cmbProc, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(p.c_str()));
    }
    SetWindowTextW(es->cmbProc, keepText.c_str());
}

LRESULT CALLBACK RecordCanvasProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    EditorState* es = g_activeEditor;
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_LBUTTONDOWN && es && SendMessageW(es->rdoKindCustom, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        SetCapture(hwnd);
        es->mouseDrawing = true;
        es->activeMouseStroke.clear();
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        const float w = std::max(1.0f, static_cast<float>(rc.right - rc.left));
        const float h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top));
        const float aspect = w / h;
        const float x = static_cast<float>(static_cast<short>(LOWORD(lParam))) / w * aspect;
        const float y = static_cast<float>(static_cast<short>(HIWORD(lParam))) / h;
        es->activeMouseStroke.push_back({x, y});
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (msg == WM_MOUSEMOVE && es && es->mouseDrawing) {
        RECT rc = {};
        GetClientRect(hwnd, &rc);
        const float w = std::max(1.0f, static_cast<float>(rc.right - rc.left));
        const float h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top));
        const float aspect = w / h;
        const float x = static_cast<float>(static_cast<short>(LOWORD(lParam))) / w * aspect;
        const float y = static_cast<float>(static_cast<short>(HIWORD(lParam))) / h;
        if (es->activeMouseStroke.empty() ||
            std::hypot(x - es->activeMouseStroke.back().x, y - es->activeMouseStroke.back().y) >= 0.008f) {
            es->activeMouseStroke.push_back({x, y});
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    if (msg == WM_LBUTTONUP && es && es->mouseDrawing) {
        ReleaseCapture();
        es->mouseDrawing = false;
        if (es->activeMouseStroke.size() >= 8 && ComputePathLength(es->activeMouseStroke) >= 0.08f) {
            es->recordedPreview = es->activeMouseStroke;
            es->liveRawPreview.clear();
        }
        es->activeMouseStroke.clear();
        UpdateEditorRecInfo(es);
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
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

        const UINT dpi = es ? es->dpi : 96;
        const float sc = static_cast<float>(dpi) / 96.0f;

        {
            Gdiplus::Graphics g(memDc);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            g.Clear(Gdiplus::Color(255, 248, 250, 252));
            Gdiplus::Pen borderPen(Gdiplus::Color(255, 148, 163, 184), 1.0f);
            g.DrawRectangle(&borderPen, 0, 0, w - 1, h - 1);

            const Gdiplus::RectF box(8.0f * sc, 8.0f * sc,
                                     std::max(10.0f, static_cast<float>(w) - 16.0f * sc),
                                     std::max(10.0f, static_cast<float>(h) - 16.0f * sc));

            if (es) {
                if (SendMessageW(es->rdoKindDir, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                    const int dirIdx = std::clamp<int>(static_cast<int>(SendMessageW(es->cmbDir, CB_GETCURSEL, 0, 0)), 0, kDirectionCount - 1);
                    DrawDirectionArrow(g, static_cast<DirectionType>(dirIdx), box, sc);
                } else if (SendMessageW(es->rdoKindBuiltin, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                    const int sIdx = std::clamp<int>(static_cast<int>(SendMessageW(es->cmbBuiltin, CB_GETCURSEL, 0, 0)), 0, kBuiltinShapeCount - 1);
                    const bool isRev = (es->chkReverse && SendMessageW(es->chkReverse, BM_GETCHECK, 0, 0) == BST_CHECKED);
                    const auto pts = GetBuiltinShapeRaw(static_cast<BuiltinShapeType>(sIdx), isRev);
                    DrawFittedPolyline(g, pts, box, Gdiplus::Color(255, 37, 99, 235), 4.0f * sc, true);
                } else if (SendMessageW(es->rdoKindTap, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                    DrawTapPreview(g, false, box, sc);
                } else if (SendMessageW(es->rdoKindDoubleTap, BM_GETCHECK, 0, 0) == BST_CHECKED) {
                    DrawTapPreview(g, true, box, sc);
                } else {
                    if (es->mouseDrawing && es->activeMouseStroke.size() >= 2) {
                        DrawFittedPolyline(g, es->activeMouseStroke, box, Gdiplus::Color(255, 59, 130, 246), 3.5f * sc, true);
                    } else if (es->liveRawPreview.size() >= 2) {
                        DrawFittedPolyline(g, es->liveRawPreview, box, Gdiplus::Color(255, 59, 130, 246), 3.5f * sc, true);
                    } else if (es->recordedPreview.size() >= 2) {
                        DrawFittedPolyline(g, es->recordedPreview, box, Gdiplus::Color(255, 16, 185, 129), 4.0f * sc, true);
                    } else {
                        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                        Gdiplus::Font hf(&ff, 12.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                        Gdiplus::SolidBrush hb(Gdiplus::Color(255, 148, 163, 184));
                        Gdiplus::StringFormat sf;
                        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                        g.DrawString(L"在此处拖动或直接多指划动录制手势", -1, &hf, box, &sf, &hb);
                    }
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

bool ValidateAndSaveEditor(EditorState* es) {
    std::wstring name = GetWindowTextStr(es->edtName);
    if (name.empty()) {
        MessageBoxW(es->hwnd, L"请输入规则名称。", L"TouchKey", MB_OK | MB_ICONWARNING);
        return false;
    }

    GestureRule r = es->draft;
    r.name = name;

    if (SendMessageW(es->rdoChGreen, BM_GETCHECK, 0, 0) == BST_CHECKED) r.triggerChannel = TriggerChannel::Green;
    else if (SendMessageW(es->rdoChYellow, BM_GETCHECK, 0, 0) == BST_CHECKED) r.triggerChannel = TriggerChannel::Yellow;
    else if (SendMessageW(es->rdoChRed, BM_GETCHECK, 0, 0) == BST_CHECKED) r.triggerChannel = TriggerChannel::Red;
    else r.triggerChannel = TriggerChannel::None;

    const bool hasChannel = (r.triggerChannel != TriggerChannel::None);
    r.reverseShape = false;

    if (SendMessageW(es->rdoF1, BM_GETCHECK, 0, 0) == BST_CHECKED) r.fingerCount = 1;
    else if (SendMessageW(es->rdoF2, BM_GETCHECK, 0, 0) == BST_CHECKED) r.fingerCount = 2;
    else if (SendMessageW(es->rdoF3, BM_GETCHECK, 0, 0) == BST_CHECKED) r.fingerCount = 3;
    else r.fingerCount = 4;

    if (SendMessageW(es->rdoKindDir, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        r.kind = GestureKind::Direction;
        if (!hasChannel && r.fingerCount < 2) r.fingerCount = 2;
        r.direction = static_cast<DirectionType>(
            std::clamp<int>(static_cast<int>(SendMessageW(es->cmbDir, CB_GETCURSEL, 0, 0)), 0, kDirectionCount - 1));
        r.customPoints.clear();
    } else if (SendMessageW(es->rdoKindBuiltin, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        r.kind = GestureKind::BuiltinShape;
        if (!hasChannel && r.fingerCount < 2) r.fingerCount = 2;
        r.builtinShape = static_cast<BuiltinShapeType>(
            std::clamp<int>(static_cast<int>(SendMessageW(es->cmbBuiltin, CB_GETCURSEL, 0, 0)), 0, kBuiltinShapeCount - 1));
        if (IsBuiltinShapeReversible(r.builtinShape)) {
            r.reverseShape = (es->chkReverse && SendMessageW(es->chkReverse, BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
        r.customPoints.clear();
    } else if (SendMessageW(es->rdoKindTap, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        r.kind = GestureKind::Tap;
        if (!hasChannel && r.fingerCount < 2) r.fingerCount = 2;
        r.customPoints.clear();
    } else if (SendMessageW(es->rdoKindDoubleTap, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        r.kind = GestureKind::DoubleTap;
        if (!hasChannel && r.fingerCount < 2) r.fingerCount = 2;
        r.customPoints.clear();
    } else {
        if (!hasChannel && r.fingerCount < 2) r.fingerCount = 2;
        if (es->recordedPreview.size() < 8) {
            MessageBoxW(es->hwnd, L"请先录制一段有效的自定义手势轨迹（至少 8 个点）。", L"TouchKey", MB_OK | MB_ICONWARNING);
            return false;
        }
        r.kind = GestureKind::CustomShape;
        r.customPoints = NormalizeTemplate(es->recordedPreview);
        if (r.customPoints.size() < 2) {
            MessageBoxW(es->hwnd, L"录制的轨迹过短或无效，请重录。", L"TouchKey", MB_OK | MB_ICONWARNING);
            return false;
        }
    }

    if (SendMessageW(es->rdoScopeApp, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        r.targetProcess = ToLowerTrim(GetWindowTextStr(es->cmbProc));
        if (r.targetProcess.empty()) {
            MessageBoxW(es->hwnd, L"请选择或输入目标进程名（例如 firefox.exe），或切换到“全局生效”。", L"TouchKey", MB_OK | MB_ICONWARNING);
            return false;
        }
    } else {
        r.targetProcess.clear();
    }

    r.actionType = static_cast<ActionType>(
        std::clamp<int>(static_cast<int>(SendMessageW(es->cmbAction, CB_GETCURSEL, 0, 0)), 0, kActionTypeCount - 1));

    if (r.actionType == ActionType::Hotkey) {
        r.hotkey.ctrl = SendMessageW(es->chkCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED;
        r.hotkey.alt = SendMessageW(es->chkAlt, BM_GETCHECK, 0, 0) == BST_CHECKED;
        r.hotkey.shift = SendMessageW(es->chkShift, BM_GETCHECK, 0, 0) == BST_CHECKED;
        r.hotkey.win = SendMessageW(es->chkWin, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const int vkIdx = static_cast<int>(SendMessageW(es->cmbVk, CB_GETCURSEL, 0, 0));
        const auto& catalog = GetVirtualKeyCatalog();
        if (vkIdx >= 0 && static_cast<size_t>(vkIdx) < catalog.size()) {
            r.hotkey.vk = catalog[static_cast<size_t>(vkIdx)].vk;
        } else {
            r.hotkey.vk = 0;
        }
        if (!r.hotkey.ctrl && !r.hotkey.alt && !r.hotkey.shift && !r.hotkey.win && r.hotkey.vk == 0) {
            MessageBoxW(es->hwnd, L"请至少选择一个按键或修饰键。", L"TouchKey", MB_OK | MB_ICONWARNING);
            return false;
        }
    } else if (r.actionType == ActionType::RunCommand) {
        r.commandPath = GetWindowTextStr(es->edtCmdPath);
        r.commandArgs = GetWindowTextStr(es->edtCmdArgs);
        if (r.commandPath.empty()) {
            MessageBoxW(es->hwnd, L"请选择或输入要运行的程序路径。", L"TouchKey", MB_OK | MB_ICONWARNING);
            return false;
        }
    }

    es->draft = r;
    es->saved = true;
    return true;
}

LRESULT CALLBACK EditorWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    EditorState* es = g_activeEditor;
    switch (msg) {
    case WM_COMMAND: {
        if (!es) break;
        const WORD id = LOWORD(wParam);
        const WORD code = HIWORD(wParam);
        if (id == IDE_CH_NONE || id == IDE_CH_GREEN || id == IDE_CH_YELLOW || id == IDE_CH_RED ||
            id == IDE_FINGER_1 || id == IDE_FINGER_2 || id == IDE_FINGER_3 || id == IDE_FINGER_4 ||
            id == IDE_KIND_DIR || id == IDE_KIND_BUILTIN || id == IDE_KIND_CUSTOM ||
            id == IDE_KIND_TAP || id == IDE_KIND_DOUBLETAP) {
            UpdateEditorVisibilityAndPreview(es);
            return 0;
        }
        if (id == IDE_CMB_QUICK_HK && code == CBN_SELCHANGE) {
            const int sel = static_cast<int>(SendMessageW(es->cmbQuickHk, CB_GETCURSEL, 0, 0));
            const auto& presets = GetQuickHotkeyPresets();
            if (sel >= 1 && static_cast<size_t>(sel - 1) < presets.size()) {
                const HotkeySpec& hk = presets[static_cast<size_t>(sel - 1)].hotkey;
                SendMessageW(es->chkCtrl, BM_SETCHECK, hk.ctrl ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(es->chkAlt, BM_SETCHECK, hk.alt ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(es->chkShift, BM_SETCHECK, hk.shift ? BST_CHECKED : BST_UNCHECKED, 0);
                SendMessageW(es->chkWin, BM_SETCHECK, hk.win ? BST_CHECKED : BST_UNCHECKED, 0);
                const auto& catalog = GetVirtualKeyCatalog();
                for (size_t i = 0; i < catalog.size(); ++i) {
                    if (catalog[i].vk == hk.vk) {
                        SendMessageW(es->cmbVk, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
                        break;
                    }
                }
                UpdateEditorVisibilityAndPreview(es);
            }
            return 0;
        }
        if (id == IDE_SCOPE_GLOBAL || id == IDE_SCOPE_APP || id == IDE_CHK_REVERSE ||
            id == IDE_CHK_CTRL || id == IDE_CHK_ALT || id == IDE_CHK_SHIFT || id == IDE_CHK_WIN ||
            ((id == IDE_CMB_DIR || id == IDE_CMB_BUILTIN ||
              id == IDE_CMB_ACTION || id == IDE_CMB_VK) &&
             code == CBN_SELCHANGE)) {
            UpdateEditorVisibilityAndPreview(es);
            return 0;
        }
        if (id == IDE_BTN_CLEAR_REC) {
            es->recordedPreview.clear();
            es->liveRawPreview.clear();
            UpdateEditorRecInfo(es);
            InvalidateRect(es->recCanvas, nullptr, FALSE);
            return 0;
        }
        if (id == IDE_BTN_REFRESH_PROC) {
            PopulateProcessCombo(es, GetWindowTextStr(es->cmbProc));
            return 0;
        }
        if (id == IDE_BTN_BROWSE) {
            wchar_t fileBuf[1024] = {};
            OPENFILENAMEW ofn = {};
            ofn.lStructSize = sizeof(ofn);
            ofn.hwndOwner = hwnd;
            ofn.lpstrFilter = L"可执行文件 (*.exe;*.bat;*.cmd)\0*.exe;*.bat;*.cmd\0所有文件 (*.*)\0*.*\0";
            ofn.lpstrFile = fileBuf;
            ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
            ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
            if (GetOpenFileNameW(&ofn)) {
                SetWindowTextW(es->edtCmdPath, fileBuf);
            }
            return 0;
        }
        if (id == IDE_BTN_SAVE) {
            if (ValidateAndSaveEditor(es)) {
                es->closed = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        if (id == IDE_BTN_CANCEL) {
            es->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (es) es->closed = true;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        if (es) {
            es->closed = true;
            if (es->font) { DeleteObject(es->font); es->font = nullptr; }
            if (es->fontBold) { DeleteObject(es->fontBold); es->fontBold = nullptr; }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool ShowRuleEditorModal(AppContext* ctx, HWND parentHwnd, bool isEdit, int editIndex, GestureRule& inOutRule) {
    static bool classesRegistered = false;
    if (!classesRegistered) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = EditorWndProc;
        wc.hInstance = ctx->hInstance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = kEditorClass;
        RegisterClassExW(&wc);

        WNDCLASSEXW rc = {};
        rc.cbSize = sizeof(rc);
        rc.lpfnWndProc = RecordCanvasProc;
        rc.hInstance = ctx->hInstance;
        rc.hCursor = LoadCursorW(nullptr, IDC_CROSS);
        rc.lpszClassName = kRecordCanvasClass;
        RegisterClassExW(&rc);
        classesRegistered = true;
    }

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForSystem();
    EditorState es;
    es.ctx = ctx;
    es.dpi = dpi;
    es.isEdit = isEdit;
    es.editIndex = editIndex;
    es.draft = inOutRule;
    es.recordedPreview = inOutRule.customPoints;
    es.font = CreateUiFont(dpi, 10, FW_NORMAL);
    es.fontBold = CreateUiFont(dpi, 10, FW_SEMIBOLD);

    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(716);
    const int winH = S(668);

    RECT parentRc = {};
    if (parentHwnd) GetWindowRect(parentHwnd, &parentRc);
    const int posX = parentHwnd ? parentRc.left + ((parentRc.right - parentRc.left) - winW) / 2
                                : (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int posY = parentHwnd ? parentRc.top + ((parentRc.bottom - parentRc.top) - winH) / 2
                                : (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        kEditorClass,
        isEdit ? L"编辑手势规则" : L"新建手势规则",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        posX, posY, winW, winH,
        parentHwnd, nullptr, ctx->hInstance, nullptr);
    if (!hwnd) {
        DeleteObject(es.font);
        DeleteObject(es.fontBold);
        return false;
    }
    es.hwnd = hwnd;
    g_activeEditor = &es;
    ctx->ruleEditorHwnd = hwnd;
    ctx->globalRulesPausedByEditor = true;

    RECT cli = {};
    GetClientRect(hwnd, &cli);
    const int cw = cli.right - cli.left;
    const int ch = cli.bottom - cli.top;
    const int mx = S(18);
    int y = S(16);

    auto mkLabel = [&](const wchar_t* text, int x, int yy, int w, int h, bool bold = false) {
        HWND lbl = CreateWindowExW(0, L"STATIC", text, WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                   x, yy, w, h, hwnd, nullptr, ctx->hInstance, nullptr);
        ApplyFont(lbl, bold ? es.fontBold : es.font);
        return lbl;
    };

    // Row 1: Rule name
    mkLabel(L"规则名称:", mx, y, S(86), S(32), true);
    es.edtName = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", es.draft.name.c_str(),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 mx + S(92), y, cw - mx * 2 - S(92), S(32),
                                 hwnd, reinterpret_cast<HMENU>(IDE_NAME), ctx->hInstance, nullptr);
    ApplyFont(es.edtName, es.font);
    y += S(44);

    // Row 2: Trigger channel (color hold bar)
    mkLabel(L"触发方式:", mx, y, S(86), S(32), true);
    es.rdoChNone = CreateWindowExW(0, L"BUTTON", L"免按直触", WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                   mx + S(92), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_NONE), ctx->hInstance, nullptr);
    es.rdoChGreen = CreateWindowExW(0, L"BUTTON", L"按住绿键", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                    mx + S(192), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_GREEN), ctx->hInstance, nullptr);
    es.rdoChYellow = CreateWindowExW(0, L"BUTTON", L"按住黄键", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                     mx + S(292), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_YELLOW), ctx->hInstance, nullptr);
    es.rdoChRed = CreateWindowExW(0, L"BUTTON", L"按住红键", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                  mx + S(392), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_RED), ctx->hInstance, nullptr);
    ApplyFont(es.rdoChNone, es.font);
    ApplyFont(es.rdoChGreen, es.font);
    ApplyFont(es.rdoChYellow, es.font);
    ApplyFont(es.rdoChRed, es.font);
    HWND chSel = es.rdoChNone;
    if (es.draft.triggerChannel == TriggerChannel::Green) chSel = es.rdoChGreen;
    else if (es.draft.triggerChannel == TriggerChannel::Yellow) chSel = es.rdoChYellow;
    else if (es.draft.triggerChannel == TriggerChannel::Red) chSel = es.rdoChRed;
    SendMessageW(chSel, BM_SETCHECK, BST_CHECKED, 0);
    y += S(46);

    // Row 3: Finger count
    mkLabel(L"手指数量:", mx, y, S(86), S(32), true);
    es.rdoF1 = CreateWindowExW(0, L"BUTTON", L"1 指", WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(92), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_1), ctx->hInstance, nullptr);
    es.rdoF2 = CreateWindowExW(0, L"BUTTON", L"2 指", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(168), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_2), ctx->hInstance, nullptr);
    es.rdoF3 = CreateWindowExW(0, L"BUTTON", L"3 指", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(244), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_3), ctx->hInstance, nullptr);
    es.rdoF4 = CreateWindowExW(0, L"BUTTON", L"4 指", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(320), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_4), ctx->hInstance, nullptr);
    ApplyFont(es.rdoF1, es.font);
    ApplyFont(es.rdoF2, es.font);
    ApplyFont(es.rdoF3, es.font);
    ApplyFont(es.rdoF4, es.font);
    HWND fSel = es.rdoF2;
    if (es.draft.fingerCount == 1) fSel = es.rdoF1;
    else if (es.draft.fingerCount == 3) fSel = es.rdoF3;
    else if (es.draft.fingerCount == 4) fSel = es.rdoF4;
    SendMessageW(fSel, BM_SETCHECK, BST_CHECKED, 0);
    y += S(46);

    // Row 3: Gesture kind + selector (left) & Canvas (right)
    const int leftW = S(392);
    mkLabel(L"手势类型:", mx, y, S(86), S(32), true);
    es.rdoKindDir = CreateWindowExW(0, L"BUTTON", L"方向", WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                    mx + S(92), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_DIR), ctx->hInstance, nullptr);
    es.rdoKindBuiltin = CreateWindowExW(0, L"BUTTON", L"图形", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                        mx + S(153), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_BUILTIN), ctx->hInstance, nullptr);
    es.rdoKindCustom = CreateWindowExW(0, L"BUTTON", L"录制", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                       mx + S(214), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_CUSTOM), ctx->hInstance, nullptr);
    es.rdoKindTap = CreateWindowExW(0, L"BUTTON", L"单击", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                    mx + S(275), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_TAP), ctx->hInstance, nullptr);
    es.rdoKindDoubleTap = CreateWindowExW(0, L"BUTTON", L"双击", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                          mx + S(336), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_DOUBLETAP), ctx->hInstance, nullptr);
    ApplyFont(es.rdoKindDir, es.font);
    ApplyFont(es.rdoKindBuiltin, es.font);
    ApplyFont(es.rdoKindCustom, es.font);
    ApplyFont(es.rdoKindTap, es.font);
    ApplyFont(es.rdoKindDoubleTap, es.font);
    HWND kSel = es.rdoKindDir;
    if (es.draft.kind == GestureKind::BuiltinShape) kSel = es.rdoKindBuiltin;
    else if (es.draft.kind == GestureKind::CustomShape) kSel = es.rdoKindCustom;
    else if (es.draft.kind == GestureKind::Tap) kSel = es.rdoKindTap;
    else if (es.draft.kind == GestureKind::DoubleTap) kSel = es.rdoKindDoubleTap;
    SendMessageW(kSel, BM_SETCHECK, BST_CHECKED, 0);

    // Canvas on the right
    const int canvasX = mx + leftW + S(16);
    const int canvasW = cw - canvasX - mx;
    const int canvasH = S(156);
    es.recCanvas = CreateWindowExW(0, kRecordCanvasClass, L"", WS_CHILD | WS_VISIBLE,
                                   canvasX, y, canvasW, canvasH,
                                   hwnd, reinterpret_cast<HMENU>(IDE_REC_CANVAS), ctx->hInstance, nullptr);

    y += S(46);
    es.cmbDir = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                mx + S(92), y, S(252), S(260), hwnd, reinterpret_cast<HMENU>(IDE_CMB_DIR), ctx->hInstance, nullptr);
    ApplyFont(es.cmbDir, es.font);
    for (int i = 0; i < kDirectionCount; ++i) {
        SendMessageW(es.cmbDir, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(DirectionDisplayName(static_cast<DirectionType>(i)).c_str()));
    }
    SendMessageW(es.cmbDir, CB_SETCURSEL, static_cast<WPARAM>(es.draft.direction), 0);

    es.cmbBuiltin = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                    mx + S(92), y, S(156), S(240), hwnd, reinterpret_cast<HMENU>(IDE_CMB_BUILTIN), ctx->hInstance, nullptr);
    ApplyFont(es.cmbBuiltin, es.font);
    for (int i = 0; i < kBuiltinShapeCount; ++i) {
        SendMessageW(es.cmbBuiltin, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(BuiltinShapeDisplayName(static_cast<BuiltinShapeType>(i)).c_str()));
    }
    SendMessageW(es.cmbBuiltin, CB_SETCURSEL, static_cast<WPARAM>(es.draft.builtinShape), 0);

    es.chkReverse = CreateWindowExW(0, L"BUTTON", L"反向绘制", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                    mx + S(256), y + S(2), S(90), S(28), hwnd, reinterpret_cast<HMENU>(IDE_CHK_REVERSE), ctx->hInstance, nullptr);
    ApplyFont(es.chkReverse, es.font);
    SendMessageW(es.chkReverse, BM_SETCHECK, es.draft.reverseShape ? BST_CHECKED : BST_UNCHECKED, 0);

    es.btnClearRec = CreateWindowExW(0, L"BUTTON", L"清空重录", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     mx + S(92), y, S(120), S(36), hwnd, reinterpret_cast<HMENU>(IDE_BTN_CLEAR_REC), ctx->hInstance, nullptr);
    ApplyFont(es.btnClearRec, es.font);

    y += S(48);
    es.lblRecInfo = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                    mx, y, leftW, S(56), hwnd, reinterpret_cast<HMENU>(IDE_REC_INFO), ctx->hInstance, nullptr);
    ApplyFont(es.lblRecInfo, es.font);

    y += S(76);

    // Row 4: Scope
    mkLabel(L"生效范围:", mx, y, S(86), S(32), true);
    es.rdoScopeGlobal = CreateWindowExW(0, L"BUTTON", L"全局生效", WS_CHILD | WS_VISIBLE | WS_GROUP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                        mx + S(92), y, S(100), S(34), hwnd, reinterpret_cast<HMENU>(IDE_SCOPE_GLOBAL), ctx->hInstance, nullptr);
    es.rdoScopeApp = CreateWindowExW(0, L"BUTTON", L"仅指定进程", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                     mx + S(200), y, S(116), S(34), hwnd, reinterpret_cast<HMENU>(IDE_SCOPE_APP), ctx->hInstance, nullptr);
    ApplyFont(es.rdoScopeGlobal, es.font);
    ApplyFont(es.rdoScopeApp, es.font);
    const bool hasProc = !es.draft.targetProcess.empty();
    SendMessageW(hasProc ? es.rdoScopeApp : es.rdoScopeGlobal, BM_SETCHECK, BST_CHECKED, 0);

    es.cmbProc = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | WS_VSCROLL | CBS_AUTOHSCROLL,
                                 mx + S(328), y + S(1), cw - mx - (mx + S(328)) - S(76), S(260),
                                 hwnd, reinterpret_cast<HMENU>(IDE_CMB_PROCESS), ctx->hInstance, nullptr);
    ApplyFont(es.cmbProc, es.font);
    PopulateProcessCombo(&es, es.draft.targetProcess);

    es.btnRefreshProc = CreateWindowExW(0, L"BUTTON", L"刷新", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                        cw - mx - S(68), y, S(68), S(34),
                                        hwnd, reinterpret_cast<HMENU>(IDE_BTN_REFRESH_PROC), ctx->hInstance, nullptr);
    ApplyFont(es.btnRefreshProc, es.font);
    y += S(48);

    // Row 5: Action type
    mkLabel(L"触发动作:", mx, y, S(86), S(32), true);
    es.cmbAction = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                   mx + S(92), y, S(280), S(300), hwnd, reinterpret_cast<HMENU>(IDE_CMB_ACTION), ctx->hInstance, nullptr);
    ApplyFont(es.cmbAction, es.font);
    for (int i = 0; i < kActionTypeCount; ++i) {
        SendMessageW(es.cmbAction, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(ActionTypeDisplayName(static_cast<ActionType>(i)).c_str()));
    }
    SendMessageW(es.cmbAction, CB_SETCURSEL, static_cast<WPARAM>(es.draft.actionType), 0);
    y += S(46);

    // Quick hotkey preset selector (one-tap fill)
    es.lblQuickHk = mkLabel(L"常用快选:", mx, y, S(86), S(30), false);
    es.cmbQuickHk = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                                    mx + S(92), y + S(1), cw - mx * 2 - S(92), S(300),
                                    hwnd, reinterpret_cast<HMENU>(IDE_CMB_QUICK_HK), ctx->hInstance, nullptr);
    ApplyFont(es.cmbQuickHk, es.font);
    SendMessageW(es.cmbQuickHk, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"— 快速填充常用快捷键 —"));
    for (const auto& qp : GetQuickHotkeyPresets()) {
        SendMessageW(es.cmbQuickHk, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(qp.label));
    }
    SendMessageW(es.cmbQuickHk, CB_SETCURSEL, 0, 0);
    const int hkRowY = y + S(40);

    // Hotkey panel (zero physical keyboard required!)
    es.chkCtrl = CreateWindowExW(0, L"BUTTON", L"Ctrl", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                 mx + S(92), hkRowY, S(74), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_CTRL), ctx->hInstance, nullptr);
    es.chkAlt = CreateWindowExW(0, L"BUTTON", L"Alt", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                mx + S(174), hkRowY, S(74), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_ALT), ctx->hInstance, nullptr);
    es.chkShift = CreateWindowExW(0, L"BUTTON", L"Shift", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                  mx + S(256), hkRowY, S(74), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_SHIFT), ctx->hInstance, nullptr);
    es.chkWin = CreateWindowExW(0, L"BUTTON", L"Win", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                mx + S(338), hkRowY, S(74), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_WIN), ctx->hInstance, nullptr);
    ApplyFont(es.chkCtrl, es.font);
    ApplyFont(es.chkAlt, es.font);
    ApplyFont(es.chkShift, es.font);
    ApplyFont(es.chkWin, es.font);
    SendMessageW(es.chkCtrl, BM_SETCHECK, es.draft.hotkey.ctrl ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es.chkAlt, BM_SETCHECK, es.draft.hotkey.alt ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es.chkShift, BM_SETCHECK, es.draft.hotkey.shift ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es.chkWin, BM_SETCHECK, es.draft.hotkey.win ? BST_CHECKED : BST_UNCHECKED, 0);

    es.cmbVk = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST | WS_VSCROLL,
                               mx + S(424), hkRowY + S(3), cw - mx - (mx + S(424)), S(300),
                               hwnd, reinterpret_cast<HMENU>(IDE_CMB_VK), ctx->hInstance, nullptr);
    ApplyFont(es.cmbVk, es.font);
    const auto& catalog = GetVirtualKeyCatalog();
    int selVk = 0;
    for (size_t i = 0; i < catalog.size(); ++i) {
        SendMessageW(es.cmbVk, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(catalog[i].label));
        if (catalog[i].vk == es.draft.hotkey.vk) {
            selVk = static_cast<int>(i);
        }
    }
    SendMessageW(es.cmbVk, CB_SETCURSEL, selVk, 0);

    es.lblHkPreview = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                      mx + S(92), hkRowY + S(46), cw - mx * 2 - S(92), S(28),
                                      hwnd, reinterpret_cast<HMENU>(IDE_LBL_HK_PREVIEW), ctx->hInstance, nullptr);
    ApplyFont(es.lblHkPreview, es.fontBold);

    // RunCommand panel (overlaps same vertical region)
    es.lblCmdPath = mkLabel(L"程序路径:", mx, y, S(86), S(32), false);
    es.edtCmdPath = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", es.draft.commandPath.c_str(),
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    mx + S(92), y, cw - mx * 2 - S(92) - S(86), S(32),
                                    hwnd, reinterpret_cast<HMENU>(IDE_EDT_CMD_PATH), ctx->hInstance, nullptr);
    es.btnBrowse = CreateWindowExW(0, L"BUTTON", L"浏览...", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   cw - mx - S(78), y, S(78), S(32),
                                   hwnd, reinterpret_cast<HMENU>(IDE_BTN_BROWSE), ctx->hInstance, nullptr);
    es.lblCmdArgs = mkLabel(L"启动参数:", mx, y + S(42), S(86), S(32), false);
    es.edtCmdArgs = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", es.draft.commandArgs.c_str(),
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    mx + S(92), y + S(42), cw - mx * 2 - S(92), S(32),
                                    hwnd, reinterpret_cast<HMENU>(IDE_EDT_CMD_ARGS), ctx->hInstance, nullptr);
    ApplyFont(es.edtCmdPath, es.font);
    ApplyFont(es.btnBrowse, es.font);
    ApplyFont(es.edtCmdArgs, es.font);

    // Bottom buttons
    const int btnY = ch - S(54);
    es.btnSave = CreateWindowExW(0, L"BUTTON", L"保存规则", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                 cw - mx - S(236), btnY, S(112), S(38),
                                 hwnd, reinterpret_cast<HMENU>(IDE_BTN_SAVE), ctx->hInstance, nullptr);
    es.btnCancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   cw - mx - S(112), btnY, S(112), S(38),
                                   hwnd, reinterpret_cast<HMENU>(IDE_BTN_CANCEL), ctx->hInstance, nullptr);
    ApplyFont(es.btnSave, es.fontBold);
    ApplyFont(es.btnCancel, es.font);

    UpdateEditorVisibilityAndPreview(&es);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (!es.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }

    ctx->globalRulesPausedByEditor = false;
    ctx->ruleEditorHwnd = nullptr;
    g_activeEditor = nullptr;

    if (es.saved) {
        inOutRule = es.draft;
        return true;
    }
    return false;
}

// ---------- Main Settings Window ----------
void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
    if (r * 2.0f > w) r = w * 0.5f;
    if (r * 2.0f > h) r = h * 0.5f;
    const float d = r * 2.0f;
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void PopulateRulesList(SettingsUiState* st);
void RebuildScopeTabs(SettingsUiState* st);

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
    int tx = mx + S(12);

    MoveWindow(st->chkEnabled, tx, ctlY, S(114), ctlH, TRUE); tx += S(120);
    MoveWindow(st->chkTriggerBar, tx, ctlY, S(74), ctlH, TRUE); tx += S(80);
    MoveWindow(st->chkToast, tx, ctlY, S(74), ctlH, TRUE); tx += S(80);
    MoveWindow(st->chkAutostart, tx, ctlY, S(86), ctlH, TRUE); tx += S(94);

    MoveWindow(st->lblSens, tx, ctlY + S(4), S(48), S(28), TRUE); tx += S(48);
    MoveWindow(st->cmbSens, tx, ctlY + S(4), S(96), S(200), TRUE);

    // Right-aligned toolbar pills inside Top Card
    const int wExit = S(58);
    const int wSys = S(84);
    const int wSheet = S(78);
    const int wElev = S(104);
    int rx = cw - mx - S(12);
    rx -= wExit; MoveWindow(st->btnExit, rx, ctlY, wExit, ctlH, TRUE);
    rx -= (S(6) + wSys); MoveWindow(st->btnTouchSettings, rx, ctlY, wSys, ctlH, TRUE);
    rx -= (S(6) + wSheet); MoveWindow(st->btnCheatSheet, rx, ctlY, wSheet, ctlH, TRUE);
    rx -= (S(6) + wElev); MoveWindow(st->btnElevate, rx, ctlY, wElev, ctlH, TRUE);

    // Main body: Left Rules Card (~60%) + Right Diagnostic Card (~40%)
    const int bodyY = topY + topCardH + S(12);
    const int bodyH = std::max(S(200), ch - bodyY - S(14));
    const int leftW = std::max(S(480), static_cast<int>((cw - mx * 2 - S(14)) * 0.60f));
    st->leftCardRc = {mx, bodyY, mx + leftW, bodyY + bodyH};

    const int cardPad = S(12);
    const int innerX = mx + cardPad;
    const int innerW = std::max(S(240), leftW - cardPad * 2);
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
    const int bGap = S(8);
    const int bW = (innerW - bGap * 4) / 5;
    MoveWindow(st->btnAdd, innerX, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnAddMobile, innerX + (bW + bGap), bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnEdit, innerX + (bW + bGap) * 2, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnDelete, innerX + (bW + bGap) * 3, bY, bW, btnRowH, TRUE);
    MoveWindow(st->btnTest, innerX + (bW + bGap) * 4, bY, bW, btnRowH, TRUE);

    const int rightX = mx + leftW + S(14);
    const int rightW = std::max(S(240), cw - rightX - mx);
    MoveWindow(st->diagCanvas, rightX, bodyY, rightW, bodyH, TRUE);

    // 5 clean columns: Name (with batch checkbox) | Gesture | Action | Toggle Switch | Drag Handle
    const int wDrag = S(44);
    const int wToggle = std::max(S(64), static_cast<int>(innerW * 0.13f));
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

std::vector<int> GetCheckedVisibleRows(SettingsUiState* st) {
    std::vector<int> out;
    if (!st || !st->lvRules) return out;
    const int count = std::min<int>(ListView_GetItemCount(st->lvRules),
                                    static_cast<int>(st->displayedRuleIndices.size()));
    for (int i = 0; i < count; ++i) {
        if (ListView_GetCheckState(st->lvRules, i)) {
            out.push_back(i);
        }
    }
    return out;
}

bool TryGetRuleIndexForRow(SettingsUiState* st, int row, size_t& outRuleIdx) {
    if (!st || !st->ctx || row < 0) return false;
    const size_t r = static_cast<size_t>(row);
    if (r >= st->displayedRuleIndices.size()) return false;
    const size_t idx = st->displayedRuleIndices[r];
    if (idx >= st->ctx->config.rules.size()) return false;
    outRuleIdx = idx;
    return true;
}

void UpdateDeleteButtonLabel(SettingsUiState* st) {
    if (!st || !st->btnDelete) return;
    const auto checked = GetCheckedVisibleRows(st);
    if (checked.empty()) {
        SetWindowTextW(st->btnDelete, L"删除");
    } else {
        const std::wstring txt = L"删除 (" + std::to_wstring(checked.size()) + L")";
        SetWindowTextW(st->btnDelete, txt.c_str());
    }
    InvalidateRect(st->btnDelete, nullptr, FALSE);
}

void SetRuleEnabledFromList(SettingsUiState* st, int row, bool enabled) {
    size_t ruleIdx = 0;
    if (!TryGetRuleIndexForRow(st, row, ruleIdx)) return;
    auto& rule = st->ctx->config.rules[ruleIdx];
    if (rule.enabled == enabled) return;
    rule.enabled = enabled;
    SaveConfig(st->ctx->config);
    if (st->ctx->onConfigChanged) st->ctx->onConfigChanged(st->ctx);
    ListView_RedrawItems(st->lvRules, row, row);
    UpdateWindow(st->lvRules);
}

bool IsListSynthesizedTouchMouse() {
    const ULONG_PTR extra = static_cast<ULONG_PTR>(GetMessageExtraInfo());
    return (extra & 0xFFFFFF00) == 0xFF515700;
}

void ApplySwipeCheckRange(SettingsUiState* st, int fromRow, int toRow) {
    if (!st || !st->lvRules) return;
    const int count = ListView_GetItemCount(st->lvRules);
    if (count <= 0) return;
    const int lo = std::clamp(std::min(fromRow, toRow), 0, count - 1);
    const int hi = std::clamp(std::max(fromRow, toRow), 0, count - 1);
    st->updatingList = true;
    for (int r = lo; r <= hi; ++r) {
        ListView_SetCheckState(st->lvRules, r, st->swipeTargetCheck ? TRUE : FALSE);
    }
    st->updatingList = false;
    UpdateDeleteButtonLabel(st);
}

int HitTestRowByY(HWND lv, int y, UINT dpi) {
    LVHITTESTINFO hti = {};
    hti.pt = {Dpi(dpi, 14), y};
    return ListView_HitTest(lv, &hti);
}

void ConfigureListViewTouchInput(HWND hwnd) {
    if (!hwnd) return;
    using SetWindowFeedbackSettingFn = BOOL(WINAPI*)(HWND, FEEDBACK_TYPE, DWORD, UINT32, const VOID*);
    static auto setFeedback = reinterpret_cast<SetWindowFeedbackSettingFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowFeedbackSetting"));
    if (setFeedback) {
        const FEEDBACK_TYPE types[] = {
            FEEDBACK_TOUCH_PRESSANDHOLD,
            FEEDBACK_TOUCH_RIGHTTAP,
        };
        BOOL disabled = FALSE;
        for (FEEDBACK_TYPE t : types) {
            setFeedback(hwnd, t, 0, sizeof(BOOL), &disabled);
        }
    }

    constexpr ULONG_PTR kTabletDisableFlags =
        0x00000001UL | // TABLET_DISABLE_PRESSANDHOLD
        0x00000008UL | // TABLET_DISABLE_PENTAPFEEDBACK
        0x00000010UL | // TABLET_DISABLE_PENBARRELFEEDBACK
        0x00010000UL | // TABLET_DISABLE_FLICKS
        0x00080000UL | // TABLET_DISABLE_SMOOTHSCROLLING
        0x00100000UL;  // TABLET_DISABLE_TOUCHSWITCH
    SetPropW(hwnd, L"MicrosoftTabletPenServiceProperty", reinterpret_cast<HANDLE>(kTabletDisableFlags));

    GESTURECONFIG gc = {};
    gc.dwID = 0;
    gc.dwWant = 0;
    gc.dwBlock = GC_ALLGESTURES;
    SetGestureConfig(hwnd, 0, 1, &gc, sizeof(gc));
}

int GetListViewHeaderBottom(HWND lv) {
    HWND hdr = ListView_GetHeader(lv);
    if (!hdr) return 0;
    RECT hrc = {};
    if (!GetWindowRect(hdr, &hrc)) return 0;
    return std::max<int>(0, hrc.bottom - hrc.top);
}

int ComputeDropSlotForY(HWND lv, int clientY, int itemCount) {
    if (itemCount <= 0) return 0;
    for (int r = 0; r < itemCount; ++r) {
        RECT irc = {};
        if (!ListView_GetItemRect(lv, r, &irc, LVIR_BOUNDS)) {
            continue;
        }
        if (clientY < (irc.top + irc.bottom) / 2) {
            return r;
        }
    }
    return itemCount;
}

int GetListViewRowHeight(HWND lv, UINT dpi) {
    RECT r = {};
    if (lv && ListView_GetItemRect(lv, 0, &r, LVIR_BOUNDS) && (r.bottom - r.top) > 0) {
        return r.bottom - r.top;
    }
    return std::max<int>(1, Dpi(dpi, 36));
}

void SelectSingleRuleRow(HWND lv, int row) {
    if (!lv || row < 0) return;
    int cur = -1;
    while ((cur = ListView_GetNextItem(lv, cur, LVNI_SELECTED)) != -1) {
        if (cur != row) {
            ListView_SetItemState(lv, cur, 0, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }
    ListView_SetItemState(lv, row, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
}

bool HitTestRuleRowAndSubItem(HWND lv, POINT clientPt, int& outRow, int& outSubItem, UINT& outFlags) {
    outRow = -1;
    outSubItem = 0;
    outFlags = 0;
    if (!lv) return false;

    LVHITTESTINFO hti = {};
    hti.pt = clientPt;
    const int row = ListView_SubItemHitTest(lv, &hti);
    if (row >= 0) {
        outRow = row;
        outSubItem = hti.iSubItem;
        outFlags = hti.flags;
        return true;
    }

    const int headerBottom = GetListViewHeaderBottom(lv);
    if (clientPt.y < headerBottom) {
        return false;
    }

    const int count = ListView_GetItemCount(lv);
    for (int r = 0; r < count; ++r) {
        RECT irc = {};
        if (!ListView_GetItemRect(lv, r, &irc, LVIR_BOUNDS)) {
            continue;
        }
        if (clientPt.y >= irc.top && clientPt.y < irc.bottom) {
            outRow = r;
            outSubItem = 0;
            // Check subitems 4 down to 1 first because col 0 LVIR_BOUNDS returns the full row rect.
            for (int c = 4; c >= 1; --c) {
                RECT src = {};
                if (ListView_GetSubItemRect(lv, r, c, LVIR_BOUNDS, &src) &&
                    clientPt.x >= src.left && clientPt.x < src.right) {
                    outSubItem = c;
                    break;
                }
            }
            return true;
        }
    }
    return false;
}

void BeginRowDragMode(HWND lv, SettingsUiState* st) {
    if (!lv || !st) return;
    st->rowTouchMode = RowTouchMode::Dragging;
    st->dragDropBefore = st->dragRow;
    SelectSingleRuleRow(lv, st->dragRow);
    SetTimer(lv, kRowDragScrollTimerId, 60, nullptr);
    if (st->lblRulesHint) {
        SetWindowTextW(st->lblRulesHint, L"拖动排序中：上下移动到目标位置后松手完成调整");
        InvalidateRect(st->lblRulesHint, nullptr, TRUE);
    }
    const int cnt = ListView_GetItemCount(lv);
    if (cnt > 0) {
        ListView_RedrawItems(lv, 0, cnt - 1);
    }
    InvalidateRect(lv, nullptr, FALSE);
    UpdateWindow(lv);
    LogLine(L"规则列表进入拖动排序: row=" + std::to_wstring(st->dragRow) +
            L", ptr=" + (st->dragUsingPointer ? L"true" : L"false"));
}

void CancelRowDragState(HWND lv, SettingsUiState* st, bool restoreHint) {
    if (!st) return;
    if (lv) {
        KillTimer(lv, kRowDragHoldTimerId);
        KillTimer(lv, kRowDragScrollTimerId);
        if (!st->dragUsingPointer && GetCapture() == lv) {
            ReleaseCapture();
        }
    }
    const bool wasDragging = (st->rowTouchMode == RowTouchMode::Dragging);
    st->rowTouchMode = RowTouchMode::None;
    st->dragRow = -1;
    st->dragDropBefore = -1;
    st->rowScrollAccumY = 0;
    if (restoreHint && st->lblRulesHint) {
        SetWindowTextW(st->lblRulesHint, kDefaultRulesHint);
        InvalidateRect(st->lblRulesHint, nullptr, TRUE);
    }
    if (wasDragging && lv) {
        InvalidateRect(lv, nullptr, FALSE);
    }
}

bool HandleRulesListDown(HWND lv, SettingsUiState* st, POINT clientPt, bool usingPointer, UINT32 pid) {
    if (!st || !st->ctx) return false;
    int row = -1;
    int subItem = 0;
    UINT flags = 0;
    if (!HitTestRuleRowAndSubItem(lv, clientPt, row, subItem, flags)) {
        return false;
    }
    size_t ruleIdx = 0;
    if (!TryGetRuleIndexForRow(st, row, ruleIdx)) {
        return false;
    }

    // 0. Drag handle column (col 4, ≡): grab and reorder immediately with 0ms delay.
    if (subItem == 4) {
        CancelRowDragState(lv, st, false);
        if (ListView_GetItemCount(lv) >= 2) {
            st->dragUsingPointer = usingPointer;
            st->dragPointerId = pid;
            st->dragRow = row;
            st->dragDropBefore = row;
            st->dragDownPt = clientPt;
            st->dragLastY = clientPt.y;
            st->rowScrollAccumY = 0;
            if (!usingPointer) {
                SetFocus(lv);
                SetCapture(lv);
            }
            BeginRowDragMode(lv, st);
            LogLine(L"规则列表手柄按下即拖动: row=" + std::to_wstring(row) +
                    L", ptr=" + (usingPointer ? L"true" : L"false"));
        }
        return true;
    }

    // 1. Toggle switch column (col 3): tap or slide horizontally to enable/disable rule.
    if (subItem == 3) {
        CancelRowDragState(lv, st, true);
        st->switchDragging = true;
        st->switchUsingPointer = usingPointer;
        st->switchPointerId = pid;
        st->switchRow = row;
        st->switchDownX = clientPt.x;
        st->switchDragged = false;
        if (!usingPointer) {
            SetCapture(lv);
        }
        return true;
    }

    // 2. Left checkbox strip (col 0 state icon / left margin): tap or swipe vertically to batch-select.
    const int checkStripW = Dpi(st->dpi, 36);
    if (subItem == 0 && ((flags & LVHT_ONITEMSTATEICON) || clientPt.x <= checkStripW)) {
        CancelRowDragState(lv, st, true);
        st->swipeSelecting = true;
        st->swipeUsingPointer = usingPointer;
        st->swipePointerId = pid;
        st->swipeTargetCheck = !ListView_GetCheckState(lv, row);
        st->swipeLastRow = row;
        ApplySwipeCheckRange(st, row, row);
        if (!usingPointer) {
            SetCapture(lv);
        }
        return true;
    }

    // 3. Body of rule row: intercept directly so WC_LISTVIEWW touch-panning / modal DragDetect cannot hijack it.
    if (!usingPointer) {
        SetFocus(lv);
    }
    CancelRowDragState(lv, st, false);
    SelectSingleRuleRow(lv, row);
    st->rowTouchMode = RowTouchMode::Armed;
    st->dragUsingPointer = usingPointer;
    st->dragPointerId = pid;
    st->dragRow = row;
    st->dragDropBefore = row;
    st->dragDownPt = clientPt;
    st->dragDownMs = GetTickCount64();
    st->dragLastY = clientPt.y;
    st->rowScrollAccumY = 0;
    if (!usingPointer) {
        SetCapture(lv);
    }
    if (ListView_GetItemCount(lv) >= 2) {
        SetTimer(lv, kRowDragHoldTimerId, kRowDragHoldMs, nullptr);
    }
    LogLine(L"规则列表行按下: row=" + std::to_wstring(row) +
            L", col=" + std::to_wstring(subItem) +
            L", ptr=" + (usingPointer ? L"true" : L"false"));
    return true;
}

bool HandleRulesListMove(HWND lv, SettingsUiState* st, POINT clientPt, bool usingPointer, UINT32 pid) {
    if (!st || !st->ctx) return false;
    if (st->switchDragging && st->switchUsingPointer == usingPointer && (!usingPointer || st->switchPointerId == pid)) {
        const int dx = clientPt.x - st->switchDownX;
        if (std::abs(dx) >= Dpi(st->dpi, 8)) {
            st->switchDragged = true;
            SetRuleEnabledFromList(st, st->switchRow, dx > 0);
        }
        return true;
    }
    if (st->swipeSelecting && st->swipeUsingPointer == usingPointer && (!usingPointer || st->swipePointerId == pid)) {
        const int curRow = HitTestRowByY(lv, clientPt.y, st->dpi);
        if (curRow >= 0 && curRow != st->swipeLastRow) {
            ApplySwipeCheckRange(st, st->swipeLastRow, curRow);
            st->swipeLastRow = curRow;
        }
        return true;
    }
    if (st->rowTouchMode == RowTouchMode::Dragging && st->dragUsingPointer == usingPointer && (!usingPointer || st->dragPointerId == pid)) {
        st->dragLastY = clientPt.y;
        const int count = ListView_GetItemCount(lv);
        const int slot = ComputeDropSlotForY(lv, clientPt.y, count);
        if (slot != st->dragDropBefore) {
            st->dragDropBefore = slot;
            InvalidateRect(lv, nullptr, FALSE);
        }
        return true;
    }
    if (st->rowTouchMode == RowTouchMode::TouchScrolling && st->dragUsingPointer == usingPointer && (!usingPointer || st->dragPointerId == pid)) {
        st->rowScrollAccumY += (st->dragLastY - clientPt.y);
        st->dragLastY = clientPt.y;
        const int rowH = GetListViewRowHeight(lv, st->dpi);
        if (std::abs(st->rowScrollAccumY) >= rowH) {
            const int steps = st->rowScrollAccumY / rowH;
            ListView_Scroll(lv, 0, steps * rowH);
            st->rowScrollAccumY -= steps * rowH;
        }
        return true;
    }
    if (st->rowTouchMode == RowTouchMode::Armed && st->dragUsingPointer == usingPointer && (!usingPointer || st->dragPointerId == pid)) {
        if (ListView_GetItemCount(lv) >= 2 && (GetTickCount64() - st->dragDownMs) >= kRowDragHoldMs) {
            KillTimer(lv, kRowDragHoldTimerId);
            BeginRowDragMode(lv, st);
            st->dragLastY = clientPt.y;
            st->dragDropBefore = ComputeDropSlotForY(lv, clientPt.y, ListView_GetItemCount(lv));
            InvalidateRect(lv, nullptr, FALSE);
            return true;
        }
        const int dx = clientPt.x - st->dragDownPt.x;
        const int dy = clientPt.y - st->dragDownPt.y;
        if (usingPointer) {
            const int thresh = Dpi(st->dpi, 24);
            if ((dx * dx + dy * dy) >= (thresh * thresh)) {
                KillTimer(lv, kRowDragHoldTimerId);
                st->rowTouchMode = RowTouchMode::TouchScrolling;
                st->rowScrollAccumY = st->dragDownPt.y - clientPt.y;
                st->dragLastY = clientPt.y;
                LogLine(L"规则列表长按转为滑动滚动: row=" + std::to_wstring(st->dragRow) +
                        L", dx=" + std::to_wstring(dx) + L", dy=" + std::to_wstring(dy));
                const int rowH = GetListViewRowHeight(lv, st->dpi);
                if (std::abs(st->rowScrollAccumY) >= rowH) {
                    const int steps = st->rowScrollAccumY / rowH;
                    ListView_Scroll(lv, 0, steps * rowH);
                    st->rowScrollAccumY -= steps * rowH;
                }
            }
        } else {
            const int thresh = Dpi(st->dpi, 8);
            if (ListView_GetItemCount(lv) >= 2 && (dx * dx + dy * dy) >= (thresh * thresh)) {
                KillTimer(lv, kRowDragHoldTimerId);
                BeginRowDragMode(lv, st);
                st->dragLastY = clientPt.y;
                st->dragDropBefore = ComputeDropSlotForY(lv, clientPt.y, ListView_GetItemCount(lv));
                InvalidateRect(lv, nullptr, FALSE);
            }
        }
        return true;
    }
    return false;
}

bool HandleRulesListUp(HWND lv, SettingsUiState* st, bool usingPointer, UINT32 pid, bool canceled) {
    if (!st || !st->ctx) return false;
    if (st->switchDragging && st->switchUsingPointer == usingPointer && (!usingPointer || st->switchPointerId == pid)) {
        const int row = st->switchRow;
        const bool dragged = st->switchDragged;
        st->switchDragging = false;
        st->switchRow = -1;
        st->switchDragged = false;
        if (!usingPointer && GetCapture() == lv) {
            ReleaseCapture();
        }
        size_t ruleIdx = 0;
        if (!canceled && !dragged && TryGetRuleIndexForRow(st, row, ruleIdx)) {
            SetRuleEnabledFromList(st, row, !st->ctx->config.rules[ruleIdx].enabled);
        }
        return true;
    }
    if (st->swipeSelecting && st->swipeUsingPointer == usingPointer && (!usingPointer || st->swipePointerId == pid)) {
        st->swipeSelecting = false;
        st->swipeLastRow = -1;
        if (!usingPointer && GetCapture() == lv) {
            ReleaseCapture();
        }
        return true;
    }
    if (st->rowTouchMode == RowTouchMode::Dragging && st->dragUsingPointer == usingPointer && (!usingPointer || st->dragPointerId == pid)) {
        const int fromRow = st->dragRow;
        const int dropBefore = st->dragDropBefore;
        CancelRowDragState(lv, st, true);
        const bool moved = !canceled && MoveRuleInConfig(st->ctx->config.rules, st->displayedRuleIndices, fromRow, dropBefore);
        LogLine(L"规则列表结束拖动排序: from=" + std::to_wstring(fromRow) +
                L", dropBefore=" + std::to_wstring(dropBefore) +
                L", canceled=" + (canceled ? L"true" : L"false") +
                L", moved=" + (moved ? L"true" : L"false"));
        if (moved) {
            SaveConfig(st->ctx->config);
            PopulateRulesList(st);
            const int newRow = (dropBefore > fromRow) ? (dropBefore - 1) : dropBefore;
            if (newRow >= 0 && newRow < ListView_GetItemCount(lv)) {
                SelectSingleRuleRow(lv, newRow);
                ListView_EnsureVisible(lv, newRow, FALSE);
            }
            if (st->ctx->onConfigChanged) {
                st->ctx->onConfigChanged(st->ctx);
            }
        }
        st->lastTapRow = -1;
        st->lastTapMs = 0;
        return true;
    }
    if (st->rowTouchMode == RowTouchMode::TouchScrolling && st->dragUsingPointer == usingPointer && (!usingPointer || st->dragPointerId == pid)) {
        CancelRowDragState(lv, st, false);
        st->lastTapRow = -1;
        st->lastTapMs = 0;
        return true;
    }
    if (st->rowTouchMode == RowTouchMode::Armed && st->dragUsingPointer == usingPointer && (!usingPointer || st->dragPointerId == pid)) {
        const int tappedRow = st->dragRow;
        const POINT downPt = st->dragDownPt;
        CancelRowDragState(lv, st, false);
        if (!canceled && tappedRow >= 0 && tappedRow < ListView_GetItemCount(lv)) {
            SetFocus(lv);
            const ULONGLONG now = GetTickCount64();
            const UINT dblMs = std::max<UINT>(GetDoubleClickTime(), 450U);
            const int dblDist = Dpi(st->dpi, 20);
            const int ddx = downPt.x - st->lastTapPt.x;
            const int ddy = downPt.y - st->lastTapPt.y;
            if (st->lastTapRow == tappedRow && (now - st->lastTapMs) <= dblMs &&
                (ddx * ddx + ddy * ddy) <= (dblDist * dblDist)) {
                st->lastTapRow = -1;
                st->lastTapMs = 0;
                PostMessageW(GetParent(lv), WM_COMMAND, MAKEWPARAM(IDC_BTN_EDIT, BN_CLICKED), 0);
            } else {
                st->lastTapRow = tappedRow;
                st->lastTapMs = now;
                st->lastTapPt = downPt;
            }
        }
        return true;
    }
    return false;
}

LRESULT CALLBACK RulesListSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR uIdSubclass, DWORD_PTR dwRefData) {
    UNREFERENCED_PARAMETER(uIdSubclass);
    auto* st = reinterpret_cast<SettingsUiState*>(dwRefData);
    switch (msg) {
    case WM_TIMER: {
        if (!st) break;
        if (wParam == kRowDragHoldTimerId) {
            KillTimer(hwnd, kRowDragHoldTimerId);
            if (st->rowTouchMode != RowTouchMode::Armed) {
                return 0;
            }
            if (st->dragRow < 0 || st->dragRow >= ListView_GetItemCount(hwnd)) {
                CancelRowDragState(hwnd, st, true);
                return 0;
            }
            BeginRowDragMode(hwnd, st);
            return 0;
        }
        if (wParam == kRowDragScrollTimerId) {
            if (st->rowTouchMode != RowTouchMode::Dragging) {
                KillTimer(hwnd, kRowDragScrollTimerId);
                return 0;
            }
            RECT cliRc = {};
            GetClientRect(hwnd, &cliRc);
            const int headerBottom = GetListViewHeaderBottom(hwnd);
            const int edgeBand = Dpi(st->dpi, 28);
            const int stepPx = GetListViewRowHeight(hwnd, st->dpi);
            bool scrolled = false;
            if (st->dragLastY < headerBottom + edgeBand) {
                ListView_Scroll(hwnd, 0, -stepPx);
                scrolled = true;
            } else if (st->dragLastY > cliRc.bottom - edgeBand) {
                ListView_Scroll(hwnd, 0, stepPx);
                scrolled = true;
            }
            if (scrolled) {
                st->dragDropBefore = ComputeDropSlotForY(hwnd, st->dragLastY, ListView_GetItemCount(hwnd));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        break;
    }
    case WM_SETCURSOR:
        if (st && st->rowTouchMode == RowTouchMode::Dragging) {
            SetCursor(LoadCursorW(nullptr, IDC_SIZENS));
            return TRUE;
        }
        break;
    case WM_GESTURENOTIFY: {
        GESTURECONFIG gc = {};
        gc.dwID = 0;
        gc.dwWant = 0;
        gc.dwBlock = GC_ALLGESTURES;
        SetGestureConfig(hwnd, 0, 1, &gc, sizeof(gc));
        return 0;
    }
    case WM_GESTURE:
        return 0;
    case WM_POINTERENTER:
    case WM_POINTERLEAVE:
        return 0;
    case WM_POINTERDOWN: {
        if (st) st->lastPointerMsgMs = GetTickCount64();
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        ScreenToClient(hwnd, &pt);
        if (HandleRulesListDown(hwnd, st, pt, true, GET_POINTERID_WPARAM(wParam))) {
            return 0;
        }
        break;
    }
    case WM_POINTERUPDATE: {
        if (st) st->lastPointerMsgMs = GetTickCount64();
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        ScreenToClient(hwnd, &pt);
        if (HandleRulesListMove(hwnd, st, pt, true, GET_POINTERID_WPARAM(wParam))) {
            return 0;
        }
        break;
    }
    case WM_POINTERUP:
        if (st) st->lastPointerMsgMs = GetTickCount64();
        if (HandleRulesListUp(hwnd, st, true, GET_POINTERID_WPARAM(wParam), false)) {
            return 0;
        }
        break;
    case WM_POINTERCAPTURECHANGED:
        if (st) {
            st->lastPointerMsgMs = GetTickCount64();
            if (st->rowTouchMode != RowTouchMode::None) {
                LogLine(L"规则列表收到 WM_POINTERCAPTURECHANGED: mode=" +
                        std::to_wstring(static_cast<int>(st->rowTouchMode)));
            }
        }
        if (HandleRulesListUp(hwnd, st, true, GET_POINTERID_WPARAM(wParam), true)) {
            return 0;
        }
        break;
    case WM_LBUTTONDBLCLK: {
        if (IsListSynthesizedTouchMouse() && st && (GetTickCount64() - st->lastPointerMsgMs) < 600ULL) {
            return 0;
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        int row = -1;
        int subItem = 0;
        UINT flags = 0;
        size_t ruleIdx = 0;
        if (st && HitTestRuleRowAndSubItem(hwnd, pt, row, subItem, flags) && TryGetRuleIndexForRow(st, row, ruleIdx)) {
            if (subItem == 3 || subItem == 4 || pt.x <= Dpi(st->dpi, 36)) {
                HandleRulesListDown(hwnd, st, pt, false, 0);
                return 0;
            }
            SelectSingleRuleRow(hwnd, row);
            st->lastTapRow = -1;
            st->lastTapMs = 0;
            PostMessageW(GetParent(hwnd), WM_COMMAND, MAKEWPARAM(IDC_BTN_EDIT, BN_CLICKED), 0);
            return 0;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        if (IsListSynthesizedTouchMouse()) {
            if (st && (st->swipeSelecting || st->switchDragging ||
                       st->rowTouchMode != RowTouchMode::None ||
                       (GetTickCount64() - st->lastPointerMsgMs) < 600ULL)) {
                return 0;
            }
            // No WM_POINTER* arrived recently: fall through and handle via mouse state machine.
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        if (HandleRulesListDown(hwnd, st, pt, false, 0)) {
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE: {
        if (IsListSynthesizedTouchMouse()) {
            if (st && (st->swipeSelecting || st->switchDragging ||
                       st->rowTouchMode != RowTouchMode::None ||
                       (GetTickCount64() - st->lastPointerMsgMs) < 600ULL)) {
                return 0;
            }
            // No WM_POINTER* arrived recently: fall through and handle via mouse state machine.
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        if (HandleRulesListMove(hwnd, st, pt, false, 0)) {
            return 0;
        }
        break;
    }
    case WM_LBUTTONUP:
        if (IsListSynthesizedTouchMouse()) {
            if (st && (st->swipeSelecting || st->switchDragging ||
                       st->rowTouchMode != RowTouchMode::None ||
                       (GetTickCount64() - st->lastPointerMsgMs) < 600ULL)) {
                return 0;
            }
            // No WM_POINTER* arrived recently: fall through and handle via mouse state machine.
        }
        if (HandleRulesListUp(hwnd, st, false, 0, false)) {
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        if (st && reinterpret_cast<HWND>(lParam) != hwnd) {
            if (st->switchDragging && !st->switchUsingPointer) {
                HandleRulesListUp(hwnd, st, false, 0, true);
            }
            if (st->swipeSelecting && !st->swipeUsingPointer) {
                HandleRulesListUp(hwnd, st, false, 0, true);
            }
            if (st->rowTouchMode != RowTouchMode::None && !st->dragUsingPointer) {
                CancelRowDragState(hwnd, st, true);
            }
        }
        break;
    case WM_CANCELMODE:
        if (st) {
            if (st->rowTouchMode != RowTouchMode::None) {
                LogLine(L"规则列表收到 WM_CANCELMODE: mode=" +
                        std::to_wstring(static_cast<int>(st->rowTouchMode)));
            }
            HandleRulesListUp(hwnd, st, st->switchUsingPointer, st->switchPointerId, true);
            HandleRulesListUp(hwnd, st, st->swipeUsingPointer, st->swipePointerId, true);
            CancelRowDragState(hwnd, st, true);
        }
        break;
    case WM_NCDESTROY:
        if (st) {
            CancelRowDragState(hwnd, st, false);
        }
        RemovePropW(hwnd, L"MicrosoftTabletPenServiceProperty");
        RemoveWindowSubclass(hwnd, RulesListSubclassProc, uIdSubclass);
        break;
    }
    return DefSubclassProc(hwnd, msg, wParam, lParam);
}

void DrawRuleToggleSwitch(HDC hdc, const RECT& cellRc, bool enabled, UINT dpi) {
    const float sc = static_cast<float>(dpi) / 96.0f;
    const float cellW = static_cast<float>(cellRc.right - cellRc.left);
    const float cellH = static_cast<float>(cellRc.bottom - cellRc.top);
    const float trackH = std::min(20.0f * sc, std::max(14.0f * sc, cellH - 10.0f * sc));
    const float trackW = std::min(38.0f * sc, std::max(trackH * 1.9f, cellW - 14.0f * sc));
    const float x = static_cast<float>(cellRc.left) + (cellW - trackW) * 0.5f;
    const float y = static_cast<float>(cellRc.top) + (cellH - trackH) * 0.5f;

    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

    Gdiplus::GraphicsPath path;
    const float d = trackH;
    path.AddArc(x, y, d, d, 90.0f, 180.0f);
    path.AddArc(x + trackW - d, y, d, d, 270.0f, 180.0f);
    path.CloseFigure();

    Gdiplus::SolidBrush trackBr(enabled ? Gdiplus::Color(255, 34, 197, 94)
                                        : Gdiplus::Color(255, 203, 213, 225));
    g.FillPath(&trackBr, &path);

    Gdiplus::Pen borderPen(enabled ? Gdiplus::Color(255, 22, 163, 74)
                                   : Gdiplus::Color(255, 148, 163, 184), 1.0f);
    g.DrawPath(&borderPen, &path);

    const float pad = 2.2f * sc;
    const float knobD = std::max(8.0f, trackH - pad * 2.0f);
    const float knobX = enabled ? (x + trackW - pad - knobD) : (x + pad);
    const float knobY = y + (trackH - knobD) * 0.5f;
    Gdiplus::SolidBrush knobBr(Gdiplus::Color(255, 255, 255, 255));
    g.FillEllipse(&knobBr, knobX, knobY, knobD, knobD);
}

void DrawRuleDragHandle(HDC hdc, const RECT& cellRc, bool active, UINT dpi) {
    const float sc = static_cast<float>(dpi) / 96.0f;
    const float cellW = static_cast<float>(cellRc.right - cellRc.left);
    const float cellH = static_cast<float>(cellRc.bottom - cellRc.top);
    const float barW = std::min(16.0f * sc, std::max(10.0f * sc, cellW - 14.0f * sc));
    const float cx = static_cast<float>(cellRc.left) + cellW * 0.5f;
    const float cy = static_cast<float>(cellRc.top) + cellH * 0.5f;
    const float x0 = cx - barW * 0.5f;
    const float x1 = cx + barW * 0.5f;
    const float dy = 4.5f * sc;

    Gdiplus::Graphics g(hdc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    Gdiplus::Pen pen(active ? Gdiplus::Color(255, 37, 99, 235)
                            : Gdiplus::Color(255, 148, 163, 184),
                     std::max(1.8f, 2.0f * sc));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    g.DrawLine(&pen, x0, cy - dy, x1, cy - dy);
    g.DrawLine(&pen, x0, cy, x1, cy);
    g.DrawLine(&pen, x0, cy + dy, x1, cy + dy);
}

// ---------- Scope Filter Pill Bar ----------
void RebuildScopeTabs(SettingsUiState* st) {
    if (!st || !st->ctx) return;
    st->scopeTabs.clear();
    const auto& rules = st->ctx->config.rules;

    size_t globalCount = 0;
    std::map<std::wstring, size_t> appCounts;
    for (const auto& r : rules) {
        const std::wstring proc = ToLowerTrim(r.targetProcess);
        if (proc.empty()) {
            ++globalCount;
        } else {
            ++appCounts[proc];
        }
    }

    st->scopeTabs.push_back({L"__ALL__", L"全部 (" + std::to_wstring(rules.size()) + L")", {}});
    st->scopeTabs.push_back({L"", L"全局 (" + std::to_wstring(globalCount) + L")", {}});
    for (const auto& kv : appCounts) {
        st->scopeTabs.push_back({kv.first, kv.first + L" (" + std::to_wstring(kv.second) + L")", {}});
    }

    bool activeExists = false;
    for (const auto& t : st->scopeTabs) {
        if (t.key == st->activeScopeKey) {
            activeExists = true;
            break;
        }
    }
    if (!activeExists) {
        st->activeScopeKey = L"__ALL__";
        st->scopeScrollX = 0;
    }

    if (st->scopeTabsHwnd) {
        InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
    }
}

void SelectScopeTabAtPoint(SettingsUiState* st, int x, int y) {
    if (!st) return;
    for (const auto& tab : st->scopeTabs) {
        if (x >= tab.rc.left && x <= tab.rc.right && y >= tab.rc.top && y <= tab.rc.bottom) {
            if (st->activeScopeKey != tab.key) {
                st->activeScopeKey = tab.key;
                PopulateRulesList(st);
            }
            if (st->scopeTabsHwnd) {
                InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
            }
            return;
        }
    }
}

LRESULT CALLBACK ScopeTabsProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsUiState* st = g_settingsState;
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONDOWN: {
        if (!st) return 0;
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        st->scopeDragging = true;
        st->scopeMoved = false;
        st->scopeDragStartX = x;
        st->scopeDragStartScroll = st->scopeScrollX;
        SetCapture(hwnd);
        return 0;
    }
    case WM_MOUSEMOVE: {
        if (!st || !st->scopeDragging) return 0;
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int dx = x - st->scopeDragStartX;
        if (std::abs(dx) >= Dpi(st->dpi, 6)) {
            st->scopeMoved = true;
        }
        if (st->scopeMoved && st->scopeMaxScrollX > 0) {
            st->scopeScrollX = std::clamp(st->scopeDragStartScroll - dx, 0, st->scopeMaxScrollX);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    case WM_LBUTTONUP: {
        if (!st || !st->scopeDragging) return 0;
        const int x = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        const int y = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        const bool moved = st->scopeMoved;
        st->scopeDragging = false;
        st->scopeMoved = false;
        if (GetCapture() == hwnd) ReleaseCapture();
        if (!moved) {
            SelectScopeTabAtPoint(st, x, y);
        }
        return 0;
    }
    case WM_CANCELMODE:
        if (st && st->scopeDragging) {
            st->scopeDragging = false;
            st->scopeMoved = false;
            if (GetCapture() == hwnd) ReleaseCapture();
        }
        return 0;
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
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
            g.Clear(Gdiplus::Color(255, 255, 255, 255));

            if (st) {
                const float sc = static_cast<float>(st->dpi) / 96.0f;
                Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                Gdiplus::Font labelFont(&ff, 12.0f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::Font activeFont(&ff, 12.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font prefixFont(&ff, 11.5f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

                Gdiplus::StringFormat sf;
                sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

                // Prefix label
                const float prefixW = 68.0f * sc;
                Gdiplus::SolidBrush prefixBr(Gdiplus::Color(255, 100, 116, 139));
                Gdiplus::StringFormat leftSf;
                leftSf.SetAlignment(Gdiplus::StringAlignmentNear);
                leftSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                g.DrawString(L"生效范围:", -1, &prefixFont,
                             Gdiplus::RectF(0.0f, 0.0f, prefixW, static_cast<float>(h)), &leftSf, &prefixBr);

                const float clipX = prefixW + 2.0f * sc;
                g.SetClip(Gdiplus::RectF(clipX, 0.0f, std::max(10.0f, static_cast<float>(w) - clipX), static_cast<float>(h)));

                const float pillH = std::min(static_cast<float>(h) - 4.0f * sc, 29.0f * sc);
                const float pillY = (static_cast<float>(h) - pillH) * 0.5f;
                const float gap = 7.0f * sc;
                const float padX = 12.0f * sc;

                // Measure total width first for scroll clamping
                float totalW = 0.0f;
                std::vector<float> tabWidths(st->scopeTabs.size(), 60.0f * sc);
                for (size_t i = 0; i < st->scopeTabs.size(); ++i) {
                    const bool active = (st->scopeTabs[i].key == st->activeScopeKey);
                    Gdiplus::RectF bound;
                    g.MeasureString(st->scopeTabs[i].label.c_str(), -1, active ? &activeFont : &labelFont,
                                    Gdiplus::PointF(0, 0), &bound);
                    tabWidths[i] = std::max(54.0f * sc, bound.Width + padX * 2.0f);
                    totalW += tabWidths[i] + (i > 0 ? gap : 0.0f);
                }
                const float availW = std::max(10.0f, static_cast<float>(w) - clipX);
                st->scopeMaxScrollX = std::max(0, static_cast<int>(std::ceil(totalW - availW + 6.0f * sc)));
                st->scopeScrollX = std::clamp(st->scopeScrollX, 0, st->scopeMaxScrollX);

                float x = clipX - static_cast<float>(st->scopeScrollX);
                for (size_t i = 0; i < st->scopeTabs.size(); ++i) {
                    const float tw = tabWidths[i];
                    const bool active = (st->scopeTabs[i].key == st->activeScopeKey);
                    st->scopeTabs[i].rc = {
                        static_cast<LONG>(std::floor(x)),
                        static_cast<LONG>(std::floor(pillY)),
                        static_cast<LONG>(std::ceil(x + tw)),
                        static_cast<LONG>(std::ceil(pillY + pillH))
                    };

                    Gdiplus::GraphicsPath pill;
                    AddRoundedRectPath(pill, x, pillY, tw, pillH, pillH * 0.5f);
                    Gdiplus::SolidBrush fillBr(active ? Gdiplus::Color(255, 37, 99, 235)
                                                      : Gdiplus::Color(255, 241, 245, 249));
                    g.FillPath(&fillBr, &pill);
                    if (!active) {
                        Gdiplus::Pen borderPen(Gdiplus::Color(255, 226, 232, 240), 1.0f);
                        g.DrawPath(&borderPen, &pill);
                    }

                    Gdiplus::SolidBrush txtBr(active ? Gdiplus::Color(255, 255, 255, 255)
                                                     : Gdiplus::Color(255, 51, 65, 85));
                    g.DrawString(st->scopeTabs[i].label.c_str(), -1, active ? &activeFont : &labelFont,
                                 Gdiplus::RectF(x, pillY, tw, pillH), &sf, &txtBr);
                    x += tw + gap;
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
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

// ---------- Owner-Drawn Fluent Buttons ----------
void DrawModernSettingsButton(const DRAWITEMSTRUCT* dis, SettingsUiState* st) {
    if (!dis || !st || !st->ctx) return;
    const UINT id = dis->CtlID;
    const RECT rc = dis->rcItem;
    const int w = std::max<int>(1, rc.right - rc.left);
    const int h = std::max<int>(1, rc.bottom - rc.top);
    const bool pressed = (dis->itemState & ODS_SELECTED) != 0;
    const bool disabled = (dis->itemState & ODS_DISABLED) != 0;
    const float sc = static_cast<float>(st->dpi) / 96.0f;

    std::wstring text = GetWindowTextStr(dis->hwndItem);
    Gdiplus::Color bgCol(255, 248, 250, 252);
    Gdiplus::Color borderCol(255, 203, 213, 225);
    Gdiplus::Color textCol(255, 30, 41, 59);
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
        else if (id == IDC_CHK_AUTOSTART) on = IsAutostartEnabled();
        drawStatusDot = true;
        radius = static_cast<float>(h) * 0.48f;
        bgCol = on ? (pressed ? Gdiplus::Color(255, 219, 234, 254) : Gdiplus::Color(255, 239, 246, 255))
                   : (pressed ? Gdiplus::Color(255, 226, 232, 240) : Gdiplus::Color(255, 241, 245, 249));
        borderCol = on ? Gdiplus::Color(255, 147, 197, 253) : Gdiplus::Color(255, 203, 213, 225);
        textCol = on ? Gdiplus::Color(255, 29, 78, 216) : Gdiplus::Color(255, 100, 116, 139);
        dotCol = on ? Gdiplus::Color(255, 37, 99, 235) : Gdiplus::Color(255, 148, 163, 184);
    } else if (id == IDC_BTN_ADD) {
        boldText = true;
        bgCol = pressed ? Gdiplus::Color(255, 29, 78, 216) : Gdiplus::Color(255, 37, 99, 235);
        borderCol = bgCol;
        textCol = Gdiplus::Color(255, 255, 255, 255);
    } else if (id == IDC_BTN_ADD_MOBILE) {
        boldText = true;
        bgCol = pressed ? Gdiplus::Color(255, 219, 234, 254) : Gdiplus::Color(255, 239, 246, 255);
        borderCol = Gdiplus::Color(255, 147, 197, 253);
        textCol = Gdiplus::Color(255, 29, 78, 216);
    } else if (id == IDC_BTN_DELETE) {
        const bool hasChecked = !GetCheckedVisibleRows(st).empty();
        if (hasChecked) {
            boldText = true;
            bgCol = pressed ? Gdiplus::Color(255, 220, 38, 38) : Gdiplus::Color(255, 239, 68, 68);
            borderCol = bgCol;
            textCol = Gdiplus::Color(255, 255, 255, 255);
        } else {
            bgCol = pressed ? Gdiplus::Color(255, 254, 226, 226) : Gdiplus::Color(255, 254, 242, 242);
            borderCol = Gdiplus::Color(255, 252, 165, 165);
            textCol = Gdiplus::Color(255, 185, 28, 28);
        }
    } else if (id == IDC_BTN_EXIT) {
        bgCol = pressed ? Gdiplus::Color(255, 254, 226, 226) : Gdiplus::Color(255, 254, 242, 242);
        borderCol = Gdiplus::Color(255, 252, 165, 165);
        textCol = Gdiplus::Color(255, 185, 28, 28);
    } else if (id == IDC_BTN_ELEVATE) {
        if (disabled || st->ctx->isElevated) {
            text = L"已获管理员";
            bgCol = Gdiplus::Color(255, 236, 253, 245);
            borderCol = Gdiplus::Color(255, 167, 243, 208);
            textCol = Gdiplus::Color(255, 6, 95, 70);
        } else {
            bgCol = pressed ? Gdiplus::Color(255, 253, 230, 138) : Gdiplus::Color(255, 255, 251, 235);
            borderCol = Gdiplus::Color(255, 252, 211, 77);
            textCol = Gdiplus::Color(255, 146, 64, 14);
        }
    } else {
        bgCol = pressed ? Gdiplus::Color(255, 226, 232, 240) : Gdiplus::Color(255, 248, 250, 252);
        borderCol = Gdiplus::Color(255, 203, 213, 225);
        textCol = Gdiplus::Color(255, 51, 65, 85);
    }

    HDC memDc = CreateCompatibleDC(dis->hDC);
    HBITMAP memBmp = CreateCompatibleBitmap(dis->hDC, w, h);
    HGDIOBJ oldBmp = SelectObject(memDc, memBmp);

    {
        Gdiplus::Graphics g(memDc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintClearTypeGridFit);
        g.Clear(Gdiplus::Color(255, 255, 255, 255));

        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path, 0.5f, 0.5f, static_cast<float>(w) - 1.5f, static_cast<float>(h) - 1.5f, radius);
        Gdiplus::SolidBrush fillBr(bgCol);
        g.FillPath(&fillBr, &path);
        Gdiplus::Pen borderPen(borderCol, 1.0f);
        g.DrawPath(&borderPen, &path);

        Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
        Gdiplus::Font f(&ff, 12.0f * sc, boldText ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush txtBr(textCol);
        Gdiplus::StringFormat sf;
        sf.SetAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

        if (drawStatusDot) {
            const float dotD = 7.0f * sc;
            Gdiplus::RectF bound;
            g.MeasureString(text.c_str(), -1, &f, Gdiplus::PointF(0, 0), &bound);
            const float gap = 5.0f * sc;
            const float total = dotD + gap + bound.Width;
            const float startX = std::max(6.0f * sc, (static_cast<float>(w) - total) * 0.5f);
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

void PopulateRulesList(SettingsUiState* st) {
    if (!st || !st->lvRules || !st->ctx) return;
    RebuildScopeTabs(st);

    st->updatingList = true;
    st->lastTapRow = -1;
    st->lastTapMs = 0;
    const int prevSel = ListView_GetNextItem(st->lvRules, -1, LVNI_SELECTED);
    ListView_DeleteAllItems(st->lvRules);
    st->displayedRuleIndices.clear();

    const auto& rules = st->ctx->config.rules;
    const bool showAll = (st->activeScopeKey == L"__ALL__");

    for (size_t i = 0; i < rules.size(); ++i) {
        const auto& r = rules[i];
        const std::wstring proc = ToLowerTrim(r.targetProcess);
        if (!showAll && proc != st->activeScopeKey) {
            continue;
        }

        const int row = static_cast<int>(st->displayedRuleIndices.size());
        st->displayedRuleIndices.push_back(i);

        LVITEMW item = {};
        item.mask = LVIF_TEXT | LVIF_PARAM;
        item.iItem = row;
        item.lParam = static_cast<LPARAM>(i);
        item.pszText = const_cast<LPWSTR>(r.name.c_str());
        ListView_InsertItem(st->lvRules, &item);

        const std::wstring gestureTxt = RuleGestureDisplayText(r);
        ListView_SetItemText(st->lvRules, row, 1, const_cast<LPWSTR>(gestureTxt.c_str()));

        std::wstring actionTxt = RuleActionDisplayText(r);
        if (showAll && !proc.empty()) {
            actionTxt += L"  [" + proc + L"]";
        }
        ListView_SetItemText(st->lvRules, row, 2, const_cast<LPWSTR>(actionTxt.c_str()));

        // Column 3 renders the interactive toggle switch via custom draw.
        ListView_SetItemText(st->lvRules, row, 3, const_cast<LPWSTR>(L""));
        // Column 4 renders the instant drag handle (≡) via custom draw.
        ListView_SetItemText(st->lvRules, row, 4, const_cast<LPWSTR>(L""));

        // Left checkbox is used for batch selection (default unchecked).
        ListView_SetCheckState(st->lvRules, row, FALSE);
    }

    if (prevSel >= 0 && static_cast<size_t>(prevSel) < st->displayedRuleIndices.size()) {
        ListView_SetItemState(st->lvRules, prevSel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    st->updatingList = false;
    UpdateDeleteButtonLabel(st);
}

void SyncSensitivityCombo(SettingsUiState* st) {
    const float ms = st->ctx->config.minScore;
    int idx = 1;
    if (ms <= 0.68f) idx = 0;
    else if (ms >= 0.76f) idx = 2;
    SendMessageW(st->cmbSens, CB_SETCURSEL, idx, 0);
}

LRESULT ApplyChannelRowCustomDraw(NMLVCUSTOMDRAW* cd, TriggerChannel ch) {
    if (!cd) {
        return CDRF_DODEFAULT;
    }
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
        return CDRF_NOTIFYITEMDRAW;
    }
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT ||
        cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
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
        return (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT)
            ? (CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT)
            : CDRF_NEWFONT;
    }
    return CDRF_DODEFAULT;
}

bool OpenPresetsPickerDialog(AppContext* ctx, HWND parentHwnd);

LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SettingsUiState* st = g_settingsState;
    switch (msg) {
    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        const UINT dpi = st ? st->dpi : GetDpiForSystem();
        mmi->ptMinTrackSize.x = Dpi(dpi, 900);
        mmi->ptMinTrackSize.y = Dpi(dpi, 520);
        return 0;
    }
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
            g.Clear(Gdiplus::Color(255, 243, 246, 250)); // Soft Fluent canvas #F3F6FA

            if (st) {
                const float sc = static_cast<float>(st->dpi) / 96.0f;
                auto drawCard = [&](const RECT& cr) {
                    if (cr.right <= cr.left || cr.bottom <= cr.top) return;
                    Gdiplus::GraphicsPath p;
                    AddRoundedRectPath(p,
                                       static_cast<float>(cr.left), static_cast<float>(cr.top),
                                       static_cast<float>(cr.right - cr.left) - 1.0f,
                                       static_cast<float>(cr.bottom - cr.top) - 1.0f,
                                       10.0f * sc);
                    Gdiplus::SolidBrush fill(Gdiplus::Color(255, 255, 255, 255));
                    Gdiplus::Pen border(Gdiplus::Color(255, 226, 232, 240), 1.0f);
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
        SetBkColor(hdc, RGB(255, 255, 255));
        if (st && ctl == st->lblRulesHint) {
            SetTextColor(hdc, (st->rowTouchMode == RowTouchMode::Dragging) ? RGB(37, 99, 235) : RGB(100, 116, 139));
        } else {
            SetTextColor(hdc, RGB(51, 65, 85));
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
            InvalidateRect(st->chkAutostart, nullptr, FALSE);
            return 0;
        }
        if (id == IDC_CHK_TRIGGER_BAR) {
            ctx->config.triggerBarVisible = !ctx->config.triggerBarVisible;
            SaveConfig(ctx->config);
            InvalidateRect(st->chkTriggerBar, nullptr, FALSE);
            if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            return 0;
        }
        if (id == IDC_BTN_ELEVATE) {
            if (!ctx->isElevated) {
                if (RestartAsAdmin(hwnd)) {
                    if (ctx->onRequestExit) ctx->onRequestExit(ctx);
                }
            }
            return 0;
        }
        if (id == IDC_BTN_CHEATSHEET) {
            if (ctx->hostHwnd) {
                PostMessageW(ctx->hostHwnd, WM_TK_TOGGLE_CHEATSHEET, 0, 0);
            }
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
            if (ShowRuleEditorModal(ctx, hwnd, false, -1, draft)) {
                draft.id = ctx->config.nextRuleId++;
                const uint64_t newId = draft.id;
                InsertRuleAfterSameChannel(ctx->config.rules, std::move(draft));
                SaveConfig(ctx->config);
                PopulateRulesList(st);
                for (size_t vRow = 0; vRow < st->displayedRuleIndices.size(); ++vRow) {
                    const size_t idx = st->displayedRuleIndices[vRow];
                    if (idx < ctx->config.rules.size() && ctx->config.rules[idx].id == newId) {
                        ListView_SetItemState(st->lvRules, static_cast<int>(vRow),
                                              LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
                        ListView_EnsureVisible(st->lvRules, static_cast<int>(vRow), FALSE);
                        break;
                    }
                }
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
            return 0;
        }
        if (id == IDC_BTN_ADD_MOBILE) {
            if (OpenPresetsPickerDialog(ctx, hwnd)) {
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
            if (ShowRuleEditorModal(ctx, hwnd, true, static_cast<int>(ruleIdx), draft)) {
                ctx->config.rules[ruleIdx] = std::move(draft);
                SaveConfig(ctx->config);
                PopulateRulesList(st);
                if (ctx->onConfigChanged) ctx->onConfigChanged(ctx);
            }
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
                    std::wstring msgText;
                    if (toErase.size() == 1) {
                        msgText = L"确定删除已勾选的规则“" + ctx->config.rules[toErase[0]].name + L"”吗？";
                    } else {
                        msgText = L"确定批量删除已勾选的 " + std::to_wstring(toErase.size()) + L" 条规则吗？";
                    }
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
            std::wstring err;
            if (rule.actionType == ActionType::Hotkey || rule.actionType == ActionType::CloseWindow ||
                rule.actionType == ActionType::MinimizeWindow || rule.actionType == ActionType::ToggleMaximize ||
                IsMouseClickAction(rule.actionType) || IsMouseScrollAction(rule.actionType)) {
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
                if (ctx->onShowToast) {
                    ctx->onShowToast(ctx, L"测试动作: " + RuleActionDisplayText(rule), true);
                }
                ExecuteAction(rule, hwnd, err);
            } else {
                if (!ExecuteAction(rule, hwnd, err)) {
                    MessageBoxW(hwnd, err.c_str(), L"执行失败", MB_OK | MB_ICONWARNING);
                } else if (ctx->onShowToast) {
                    ctx->onShowToast(ctx, L"已执行: " + RuleActionDisplayText(rule), true);
                }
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
                ApplyChannelRowCustomDraw(cd, rule.triggerChannel);
                if (st->rowTouchMode == RowTouchMode::Dragging && row == st->dragRow) {
                    cd->clrTextBk = RGB(219, 234, 254);
                }
                if (!rule.enabled) {
                    cd->clrText = RGB(148, 163, 184);
                }
                return CDRF_NOTIFYSUBITEMDRAW | CDRF_NEWFONT;
            }
            if (cd->nmcd.dwDrawStage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM)) {
                ApplyChannelRowCustomDraw(cd, rule.triggerChannel);
                if (st->rowTouchMode == RowTouchMode::Dragging && row == st->dragRow) {
                    cd->clrTextBk = RGB(219, 234, 254);
                }
                if (!rule.enabled) {
                    cd->clrText = RGB(148, 163, 184);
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
                        DrawRuleDragHandle(cd->nmcd.hdc, subRc, active, st->dpi);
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
                return 0; // Ignore double-clicks on toggle switch, drag handle, or checkbox strip.
            }
            PostMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_EDIT, BN_CLICKED), 0);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        // Hide to tray instead of exiting the background gesture listener.
        ShowWindow(hwnd, SW_HIDE);
        ShowToastMessage(L"TouchKey 已最小化到托盘运行（双击程序或托盘图标可重新打开）", true, 1600);
        return 0;
    case WM_DESTROY:
        if (st) {
            if (st->ctx) st->ctx->settingsHwnd = nullptr;
            if (st->rowHeightImgList) { ImageList_Destroy(st->rowHeightImgList); st->rowHeightImgList = nullptr; }
            if (st->bgCardBrush) { DeleteObject(st->bgCardBrush); st->bgCardBrush = nullptr; }
            if (st->font) { DeleteObject(st->font); st->font = nullptr; }
            if (st->fontBold) { DeleteObject(st->fontBold); st->fontBold = nullptr; }
            if (st->fontSmall) { DeleteObject(st->fontSmall); st->fontSmall = nullptr; }
            delete st;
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

    const UINT dpi = GetDpiForSystem();
    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(1080);
    const int winH = S(660);
    const int posX = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int posY = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    auto* st = new SettingsUiState();
    st->ctx = ctx;
    st->dpi = dpi;
    st->font = CreateUiFont(dpi, 10, FW_NORMAL);
    st->fontBold = CreateUiFont(dpi, 10, FW_SEMIBOLD);
    st->fontSmall = CreateUiFont(dpi, 9, FW_NORMAL);
    st->bgCardBrush = CreateSolidBrush(RGB(255, 255, 255));
    g_settingsState = st;

    HWND hwnd = CreateWindowExW(
        0,
        kSettingsClass,
        L"TouchKey · 触屏手势工具",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        posX, posY, winW, winH,
        nullptr, nullptr, ctx->hInstance, nullptr);
    if (!hwnd) {
        if (st->bgCardBrush) DeleteObject(st->bgCardBrush);
        delete st;
        g_settingsState = nullptr;
        return;
    }
    ctx->settingsHwnd = hwnd;

    // Best-effort Windows 11 caption tint matching the Fluent canvas (#F3F6FA).
    const COLORREF captionColor = RGB(243, 246, 250);
    DwmSetWindowAttribute(hwnd, 35 /* DWMWA_CAPTION_COLOR */, &captionColor, sizeof(captionColor));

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
    st->btnExit = CreateWindowExW(0, L"BUTTON", L"退出",
                                  WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_EXIT), ctx->hInstance, nullptr);

    st->scopeTabsHwnd = CreateWindowExW(0, kScopeTabsClass, L"", WS_CHILD | WS_VISIBLE,
                                        0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_SCOPE_TABS), ctx->hInstance, nullptr);
    st->lblRulesHint = CreateWindowExW(0, L"STATIC",
                                       kDefaultRulesHint,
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

    st->btnAdd = CreateWindowExW(0, L"BUTTON", L"+ 新建规则", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                 0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ADD), ctx->hInstance, nullptr);
    st->btnAddMobile = CreateWindowExW(0, L"BUTTON", L"+ 常用手势包", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                       0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ADD_MOBILE), ctx->hInstance, nullptr);
    st->btnEdit = CreateWindowExW(0, L"BUTTON", L"编辑", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
                                  0, 0, 10, 10, hwnd, reinterpret_cast<HMENU>(IDC_BTN_EDIT), ctx->hInstance, nullptr);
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

    LayoutSettingsWindow(st, hwnd);
    RefreshSettingsControls(ctx);

    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
}

void RefreshSettingsControls(AppContext* ctx) {
    if (!g_settingsState || !ctx) return;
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

void NotifyEditorRawStroke(AppContext* ctx,
                           const CompletedStroke& stroke,
                           const std::vector<Point2D>& liveCentroid,
                           int liveCount) {
    if (!ctx || !g_activeEditor || !g_activeEditor->hwnd) return;
    if (SendMessageW(g_activeEditor->rdoKindCustom, BM_GETCHECK, 0, 0) != BST_CHECKED) {
        return;
    }

    if (!stroke.points.empty() && stroke.fingerCount >= 2) {
        g_activeEditor->recordedPreview = stroke.points;
        g_activeEditor->liveRawPreview.clear();
        g_activeEditor->liveRawFingerCount = 0;
        UpdateEditorRecInfo(g_activeEditor);
        InvalidateRect(g_activeEditor->recCanvas, nullptr, FALSE);
    } else if (!liveCentroid.empty() && liveCount >= 2) {
        g_activeEditor->liveRawPreview = liveCentroid;
        g_activeEditor->liveRawFingerCount = liveCount;
        InvalidateRect(g_activeEditor->recCanvas, nullptr, FALSE);
    } else if (g_activeEditor->liveRawPreview.size() > 0 && liveCount == 0) {
        g_activeEditor->liveRawPreview.clear();
        g_activeEditor->liveRawFingerCount = 0;
        InvalidateRect(g_activeEditor->recCanvas, nullptr, FALSE);
    }
}

namespace {

struct SysGesturesDialogState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    bool closed = false;
};

SysGesturesDialogState* g_sysDlg = nullptr;

LRESULT CALLBACK SysGesturesWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    SysGesturesDialogState* ds = g_sysDlg;
    switch (msg) {
    case WM_COMMAND: {
        if (!ds || !ds->ctx) break;
        const WORD id = LOWORD(wParam);

        if (id == IDSG_BTN_OPEN_SETTINGS) {
            ShellExecuteW(hwnd, L"open", L"ms-settings:devices-touch", nullptr, nullptr, SW_SHOWNORMAL);
            return 0;
        }
        if (id == IDSG_BTN_CLOSE) {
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
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

void OpenSystemGesturesDialog(AppContext* ctx, HWND parentHwnd) {
    if (!ctx) return;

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

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForSystem();
    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(600);
    const int winH = S(260);

    RECT pr = {};
    if (parentHwnd) GetWindowRect(parentHwnd, &pr);
    const int posX = parentHwnd ? pr.left + ((pr.right - pr.left) - winW) / 2
                                : (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int posY = parentHwnd ? pr.top + ((pr.bottom - pr.top) - winH) / 2
                                : (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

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
    ds.hwnd = hwnd;
    g_sysDlg = &ds;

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
                                          WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                          mx, ch - S(52), S(200), S(38), hwnd,
                                          reinterpret_cast<HMENU>(IDSG_BTN_OPEN_SETTINGS), ctx->hInstance, nullptr);
    HWND btnClose = CreateWindowExW(0, L"BUTTON", L"关闭",
                                    WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                    cw - mx - S(104), ch - S(52), S(104), S(38), hwnd,
                                    reinterpret_cast<HMENU>(IDSG_BTN_CLOSE), ctx->hInstance, nullptr);
    ApplyFont(btnWinSettings, ds.fontBold);
    ApplyFont(btnClose, ds.font);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (!ds.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd && IsWindow(parentHwnd)) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }
    g_sysDlg = nullptr;
}

namespace {

struct PresetsPickerState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HWND lvPresets = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    bool addedAny = false;
    bool closed = false;
};

PresetsPickerState* g_presetsDlg = nullptr;

void SetPresetChecksByChannels(PresetsPickerState* ps,
                               bool green,
                               bool yellow,
                               bool red) {
    if (!ps || !ps->lvPresets) return;
    const auto& catalog = GetCommonPresetCatalog();
    for (size_t i = 0; i < catalog.size(); ++i) {
        const TriggerChannel ch = catalog[i].rule.triggerChannel;
        if (!green && !yellow && !red) {
            ListView_SetCheckState(ps->lvPresets, static_cast<int>(i), FALSE);
        } else if ((green && ch == TriggerChannel::Green) ||
                   (yellow && ch == TriggerChannel::Yellow) ||
                   (red && ch == TriggerChannel::Red)) {
            ListView_SetCheckState(ps->lvPresets, static_cast<int>(i), TRUE);
        }
    }
}

LRESULT CALLBACK PresetsPickerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PresetsPickerState* ps = g_presetsDlg;
    switch (msg) {
    case WM_COMMAND: {
        if (!ps || !ps->ctx) break;
        const WORD id = LOWORD(wParam);
        if (id == IDPR_BTN_SEL_ALL_COLORS) {
            SetPresetChecksByChannels(ps, true, true, true);
            return 0;
        }
        if (id == IDPR_BTN_SEL_GREEN) {
            SetPresetChecksByChannels(ps, true, false, false);
            return 0;
        }
        if (id == IDPR_BTN_SEL_YELLOW) {
            SetPresetChecksByChannels(ps, false, true, false);
            return 0;
        }
        if (id == IDPR_BTN_SEL_RED) {
            SetPresetChecksByChannels(ps, false, false, true);
            return 0;
        }
        if (id == IDPR_BTN_CLEAR) {
            SetPresetChecksByChannels(ps, false, false, false);
            return 0;
        }
        if (id == IDPR_BTN_ADD_SELECTED) {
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
        if (id == IDPR_BTN_CANCEL) {
            ps->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_NOTIFY: {
        const auto* hdr = reinterpret_cast<const NMHDR*>(lParam);
        if (hdr->idFrom == IDPR_LV_PRESETS && hdr->code == NM_CUSTOMDRAW) {
            auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(lParam);
            if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
                return CDRF_NOTIFYITEMDRAW;
            }
            const auto& catalog = GetCommonPresetCatalog();
            const size_t idx = static_cast<size_t>(cd->nmcd.dwItemSpec);
            if (idx < catalog.size()) {
                return ApplyChannelRowCustomDraw(cd, catalog[idx].rule.triggerChannel);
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
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

bool OpenPresetsPickerDialog(AppContext* ctx, HWND parentHwnd) {
    if (!ctx) return false;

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

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForSystem();
    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(760);
    const int winH = S(520);

    RECT pr = {};
    if (parentHwnd) GetWindowRect(parentHwnd, &pr);
    const int posX = parentHwnd ? pr.left + ((pr.right - pr.left) - winW) / 2
                                : (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
    const int posY = parentHwnd ? pr.top + ((pr.bottom - pr.top) - winH) / 2
                                : (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;

    PresetsPickerState ps;
    ps.ctx = ctx;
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
    ps.hwnd = hwnd;
    g_presetsDlg = &ps;

    RECT cli = {};
    GetClientRect(hwnd, &cli);
    const int cw = cli.right - cli.left;
    const int ch = cli.bottom - cli.top;
    const int mx = S(16);

    HWND lbl = CreateWindowExW(0, L"STATIC",
                               L"勾选要批量添加的常用快捷键手势（存在相同手势时可选择覆盖或跳过）：",
                               WS_CHILD | WS_VISIBLE,
                               mx, S(14), cw - mx * 2, S(24), hwnd, nullptr, ctx->hInstance, nullptr);
    ApplyFont(lbl, ps.fontBold);

    const int qy = S(44);
    HWND bAllColors = CreateWindowExW(0, L"BUTTON", L"全选颜色通道", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                      mx, qy, S(122), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_ALL_COLORS), ctx->hInstance, nullptr);
    HWND bGreen = CreateWindowExW(0, L"BUTTON", L"勾选绿键", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  mx + S(128), qy, S(88), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_GREEN), ctx->hInstance, nullptr);
    HWND bYellow = CreateWindowExW(0, L"BUTTON", L"勾选黄键", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                   mx + S(222), qy, S(88), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_YELLOW), ctx->hInstance, nullptr);
    HWND bRed = CreateWindowExW(0, L"BUTTON", L"勾选红键", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                mx + S(316), qy, S(88), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_SEL_RED), ctx->hInstance, nullptr);
    HWND bClear = CreateWindowExW(0, L"BUTTON", L"清空勾选", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                  mx + S(416), qy, S(86), S(34), hwnd, reinterpret_cast<HMENU>(IDPR_BTN_CLEAR), ctx->hInstance, nullptr);
    for (HWND bh : {bAllColors, bGreen, bYellow, bRed, bClear}) {
        ApplyFont(bh, ps.font);
    }

    const int lvY = qy + S(44);
    const int lvH = ch - lvY - S(64);
    ps.lvPresets = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                   WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
                                   mx, lvY, cw - mx * 2, lvH,
                                   hwnd, reinterpret_cast<HMENU>(IDPR_LV_PRESETS), ctx->hInstance, nullptr);
    ApplyFont(ps.lvPresets, ps.font);
    ListView_SetExtendedListViewStyle(ps.lvPresets, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_CHECKBOXES | LVS_EX_DOUBLEBUFFER);

    const int innerW = cw - mx * 2 - S(24);
    LVCOLUMNW col = {};
    col.mask = LVCF_TEXT | LVCF_WIDTH;
    col.cx = static_cast<int>(innerW * 0.22f);
    col.pszText = const_cast<LPWSTR>(L"分类");
    ListView_InsertColumn(ps.lvPresets, 0, &col);
    col.cx = static_cast<int>(innerW * 0.22f);
    col.pszText = const_cast<LPWSTR>(L"规则名称");
    ListView_InsertColumn(ps.lvPresets, 1, &col);
    col.cx = static_cast<int>(innerW * 0.28f);
    col.pszText = const_cast<LPWSTR>(L"指法与手势");
    ListView_InsertColumn(ps.lvPresets, 2, &col);
    col.cx = static_cast<int>(innerW * 0.28f);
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
    HWND btnAdd = CreateWindowExW(0, L"BUTTON", L"添加所选规则", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                                  cw - mx - S(246), by, S(132), S(38), hwnd,
                                  reinterpret_cast<HMENU>(IDPR_BTN_ADD_SELECTED), ctx->hInstance, nullptr);
    HWND btnCancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON,
                                     cw - mx - S(104), by, S(104), S(38), hwnd,
                                     reinterpret_cast<HMENU>(IDPR_BTN_CANCEL), ctx->hInstance, nullptr);
    ApplyFont(btnAdd, ps.fontBold);
    ApplyFont(btnCancel, ps.font);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (!ps.closed && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd && IsWindow(parentHwnd)) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }
    g_presetsDlg = nullptr;
    return ps.addedAny;
}

} // namespace

} // namespace touchkey
