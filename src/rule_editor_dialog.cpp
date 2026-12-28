#include "settings_internal.h"
#include "action_executor.h"
#include "presets.h"
#include "str_util.h"
#include "ui_draw.h"

#include <commdlg.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace touchkey {

namespace {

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
    IDE_LBL_QUICK_HK = 2032,
    IDE_CMB_QUICK_HK = 2033,
    IDE_CH_NONE = 2034,
    IDE_CH_GREEN = 2035,
    IDE_CH_YELLOW = 2036,
    IDE_CH_RED = 2037,
    IDE_CHK_REVERSE = 2038,
    IDE_BTN_CAPTURE_KEY = 2040,
};

struct EditorState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    UINT dpi = 96;
    UiPalette palette;

    bool isEdit = false;
    int editIndex = -1;
    bool saved = false;
    bool closed = false;
    bool capturingKey = false;
    GestureRule draft;

    // Recording canvas state
    bool mouseDrawing = false;
    bool pointerDrawing = false;
    UINT32 pointerDrawId = 0;
    std::vector<Point2D> activeMouseStroke;
    std::vector<Point2D> recordedPreview;
    std::vector<Point2D> liveRawPreview;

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
    HWND btnCaptureKey = nullptr;
    HWND lblHkPreview = nullptr;
    HWND lblCmdPath = nullptr, edtCmdPath = nullptr, btnBrowse = nullptr;
    HWND lblCmdArgs = nullptr, edtCmdArgs = nullptr;
    HWND btnSave = nullptr, btnCancel = nullptr;
};

// Only used for NotifyEditorRawStroke routing from main.cpp; window procs use GWLP_USERDATA.
EditorState* g_liveEditorForStroke = nullptr;

int GetSelectedFingerCount(EditorState* es) {
    if (SendMessageW(es->rdoF1, BM_GETCHECK, 0, 0) == BST_CHECKED) return 1;
    if (SendMessageW(es->rdoF2, BM_GETCHECK, 0, 0) == BST_CHECKED) return 2;
    if (SendMessageW(es->rdoF3, BM_GETCHECK, 0, 0) == BST_CHECKED) return 3;
    return 4;
}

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
        const bool hasChannel = (SendMessageW(es->rdoChNone, BM_GETCHECK, 0, 0) != BST_CHECKED);
        if (es->recordedPreview.size() >= 8) {
            SetWindowTextW(es->lblRecInfo,
                           (L"已录制 " + std::to_wstring(es->recordedPreview.size()) +
                            L" 个采样点（可直接重画覆盖）").c_str());
        } else if (hasChannel) {
            SetWindowTextW(es->lblRecInfo,
                           L"可按住对应颜色键在屏幕划动录制 1/2 指轨迹，或在右侧框内直接拖动录制");
        } else {
            SetWindowTextW(es->lblRecInfo,
                           L"请用当前选择的手指数在屏幕划动，或在此框内拖动鼠标/单指录制");
        }
    }
}

void UpdateCaptureButtonState(EditorState* es) {
    if (!es || !es->btnCaptureKey) return;
    SetWindowTextW(es->btnCaptureKey, es->capturingKey ? L"请按键..." : L"键盘捕获");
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

    if (es->ctx) {
        es->ctx->editorAllowsChannelRecording = (isCustom && hasChannel);
        es->ctx->editorRecordingFingers = GetSelectedFingerCount(es);
    }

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

    if (!isHotkey && es->capturingKey) {
        es->capturingKey = false;
        UpdateCaptureButtonState(es);
    }

    ShowWindow(es->lblQuickHk, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->cmbQuickHk, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkCtrl, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkAlt, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkShift, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->chkWin, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->cmbVk, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->btnCaptureKey, isHotkey ? SW_SHOW : SW_HIDE);
    ShowWindow(es->lblHkPreview, isHotkey ? SW_SHOW : SW_HIDE);

    ShowWindow(es->lblCmdPath, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->edtCmdPath, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->btnBrowse, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->lblCmdArgs, isCmd ? SW_SHOW : SW_HIDE);
    ShowWindow(es->edtCmdArgs, isCmd ? SW_SHOW : SW_HIDE);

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

void ApplyCapturedKey(EditorState* es, WPARAM vk) {
    if (!es) return;
    const uint16_t key = static_cast<uint16_t>(vk);
    if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL ||
        key == VK_MENU || key == VK_LMENU || key == VK_RMENU ||
        key == VK_SHIFT || key == VK_LSHIFT || key == VK_RSHIFT ||
        key == VK_LWIN || key == VK_RWIN) {
        return; // Wait for primary non-modifier key (Esc cancels capture).
    }
    if (key == VK_ESCAPE) {
        es->capturingKey = false;
        UpdateCaptureButtonState(es);
        return;
    }

    const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    const bool alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
    const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
    const bool win = ((GetKeyState(VK_LWIN) & 0x8000) != 0) || ((GetKeyState(VK_RWIN) & 0x8000) != 0);

    SendMessageW(es->chkCtrl, BM_SETCHECK, ctrl ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es->chkAlt, BM_SETCHECK, alt ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es->chkShift, BM_SETCHECK, shift ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es->chkWin, BM_SETCHECK, win ? BST_CHECKED : BST_UNCHECKED, 0);

    const auto& catalog = GetVirtualKeyCatalog();
    for (size_t i = 0; i < catalog.size(); ++i) {
        if (catalog[i].vk == key) {
            SendMessageW(es->cmbVk, CB_SETCURSEL, static_cast<WPARAM>(i), 0);
            break;
        }
    }

    es->capturingKey = false;
    UpdateCaptureButtonState(es);
    UpdateEditorVisibilityAndPreview(es);
}

void RecordPointInCanvas(HWND hwnd, EditorState* es, int cx, int cy, bool isStart) {
    RECT rc = {};
    GetClientRect(hwnd, &rc);
    const float w = std::max(1.0f, static_cast<float>(rc.right - rc.left));
    const float h = std::max(1.0f, static_cast<float>(rc.bottom - rc.top));
    const float aspect = w / h;
    const float x = static_cast<float>(cx) / w * aspect;
    const float y = static_cast<float>(cy) / h;
    if (isStart) {
        es->activeMouseStroke.clear();
        es->activeMouseStroke.push_back({x, y});
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (es->activeMouseStroke.empty() ||
               std::hypot(x - es->activeMouseStroke.back().x, y - es->activeMouseStroke.back().y) >= 0.008f) {
        es->activeMouseStroke.push_back({x, y});
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void FinishCanvasStroke(EditorState* es) {
    if (es->activeMouseStroke.size() >= 8 && ComputePathLength(es->activeMouseStroke) >= 0.08f) {
        es->recordedPreview = es->activeMouseStroke;
        es->liveRawPreview.clear();
    }
    es->activeMouseStroke.clear();
    UpdateEditorRecInfo(es);
    if (es->recCanvas) {
        InvalidateRect(es->recCanvas, nullptr, FALSE);
    }
}

LRESULT CALLBACK RecordCanvasProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* es = reinterpret_cast<EditorState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_POINTERDOWN && es && SendMessageW(es->rdoKindCustom, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        ScreenToClient(hwnd, &pt);
        es->pointerDrawing = true;
        es->pointerDrawId = GET_POINTERID_WPARAM(wParam);
        es->mouseDrawing = false;
        RecordPointInCanvas(hwnd, es, pt.x, pt.y, true);
        return 0;
    }
    if (msg == WM_POINTERUPDATE && es && es->pointerDrawing &&
        GET_POINTERID_WPARAM(wParam) == es->pointerDrawId) {
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        ScreenToClient(hwnd, &pt);
        RecordPointInCanvas(hwnd, es, pt.x, pt.y, false);
        return 0;
    }
    if ((msg == WM_POINTERUP || msg == WM_POINTERCAPTURECHANGED) && es && es->pointerDrawing &&
        GET_POINTERID_WPARAM(wParam) == es->pointerDrawId) {
        es->pointerDrawing = false;
        es->pointerDrawId = 0;
        if (msg == WM_POINTERUP) {
            FinishCanvasStroke(es);
        } else {
            es->activeMouseStroke.clear();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }
    if (msg == WM_LBUTTONDOWN && es && !es->pointerDrawing &&
        SendMessageW(es->rdoKindCustom, BM_GETCHECK, 0, 0) == BST_CHECKED) {
        if (IsSynthesizedTouchMouse()) {
            return 0;
        }
        SetCapture(hwnd);
        es->mouseDrawing = true;
        RecordPointInCanvas(hwnd, es,
                            static_cast<int>(static_cast<short>(LOWORD(lParam))),
                            static_cast<int>(static_cast<short>(HIWORD(lParam))), true);
        return 0;
    }
    if (msg == WM_MOUSEMOVE && es && es->mouseDrawing) {
        if (IsSynthesizedTouchMouse()) {
            return 0;
        }
        RecordPointInCanvas(hwnd, es,
                            static_cast<int>(static_cast<short>(LOWORD(lParam))),
                            static_cast<int>(static_cast<short>(HIWORD(lParam))), false);
        return 0;
    }
    if (msg == WM_LBUTTONUP && es && es->mouseDrawing) {
        if (GetCapture() == hwnd) ReleaseCapture();
        es->mouseDrawing = false;
        FinishCanvasStroke(es);
        return 0;
    }
    if ((msg == WM_CAPTURECHANGED || msg == WM_CANCELMODE) && es) {
        if (es->mouseDrawing) {
            es->mouseDrawing = false;
            es->activeMouseStroke.clear();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (msg == WM_CANCELMODE && es->pointerDrawing) {
            es->pointerDrawing = false;
            es->pointerDrawId = 0;
            es->activeMouseStroke.clear();
            InvalidateRect(hwnd, nullptr, FALSE);
        }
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
                    if ((es->mouseDrawing || es->pointerDrawing) && es->activeMouseStroke.size() >= 2) {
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
                        g.DrawString(L"在此处拖动或按要求在屏幕划动录制", -1, &hf, box, &sf, &hb);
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
    r.fingerCount = GetSelectedFingerCount(es);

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

    // Check for duplicate/conflicting enabled rule in same channel/fingers/gesture/scope.
    if (es->ctx && r.enabled && r.kind != GestureKind::CustomShape) {
        const int conflictIdx = FindConflictingRuleIndex(es->ctx->config, r, es->isEdit ? es->editIndex : -1);
        if (conflictIdx >= 0 && static_cast<size_t>(conflictIdx) < es->ctx->config.rules.size()) {
            const auto& conflictRule = es->ctx->config.rules[static_cast<size_t>(conflictIdx)];
            const std::wstring prompt =
                L"当前手势与已启用的规则“" + conflictRule.name + L"”（" +
                RuleGestureDisplayText(conflictRule) + L"）完全冲突。\n\n"
                L"• 是：停用旧冲突规则并保存当前规则\n"
                L"• 否：仍然保留两条规则并保存\n"
                L"• 取消：返回继续修改";
            const int ans = MessageBoxW(es->hwnd, prompt.c_str(), L"检测到手势冲突",
                                        MB_YESNOCANCEL | MB_ICONQUESTION);
            if (ans == IDCANCEL) {
                return false;
            }
            if (ans == IDYES) {
                es->ctx->config.rules[static_cast<size_t>(conflictIdx)].enabled = false;
            }
        }
    }

    es->draft = r;
    es->saved = true;
    return true;
}

LRESULT CALLBACK EditorWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* es = reinterpret_cast<EditorState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_COMMAND: {
        if (!es) break;
        const WORD id = LOWORD(wParam);
        const WORD code = HIWORD(wParam);
        if (id == IDE_BTN_CAPTURE_KEY) {
            es->capturingKey = !es->capturingKey;
            UpdateCaptureButtonState(es);
            if (es->capturingKey) {
                SetFocus(hwnd);
            }
            return 0;
        }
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
        if (id == IDOK) {
            if (ValidateAndSaveEditor(es)) {
                es->closed = true;
                DestroyWindow(hwnd);
            }
            return 0;
        }
        if (id == IDCANCEL) {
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

} // namespace

bool ShowRuleEditorModal(AppContext* ctx, HWND parentHwnd, bool isEdit, int editIndex,
                         GestureRule& inOutRule, int themeMode) {
    if (!ctx) return false;
    if (ctx->ruleEditorHwnd && IsWindow(ctx->ruleEditorHwnd)) {
        SetForegroundWindow(ctx->ruleEditorHwnd);
        return false;
    }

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

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForMonitorRect(GetTouchMonitorRect());
    EditorState es;
    es.ctx = ctx;
    es.dpi = dpi;
    es.palette = ResolveUiPalette(themeMode);
    es.isEdit = isEdit;
    es.editIndex = editIndex;
    es.draft = inOutRule;
    es.recordedPreview = inOutRule.customPoints;
    es.font = CreateUiFont(dpi, 10, FW_NORMAL);
    es.fontBold = CreateUiFont(dpi, 10, FW_SEMIBOLD);

    auto S = [dpi](int v) { return Dpi(dpi, v); };
    const int winW = S(716);
    const int winH = S(676);

    RECT parentRc = {};
    if (parentHwnd) GetWindowRect(parentHwnd, &parentRc);
    const RECT monRc = GetTouchMonitorRect();
    const int posX = parentHwnd ? parentRc.left + ((parentRc.right - parentRc.left) - winW) / 2
                                : monRc.left + ((monRc.right - monRc.left) - winW) / 2;
    const int posY = parentHwnd ? parentRc.top + ((parentRc.bottom - parentRc.top) - winH) / 2
                                : monRc.top + ((monRc.bottom - monRc.top) - winH) / 2;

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
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&es));
    es.hwnd = hwnd;
    g_liveEditorForStroke = &es;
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

    mkLabel(L"规则名称:", mx, y, S(86), S(32), true);
    es.edtName = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", es.draft.name.c_str(),
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                 mx + S(92), y, cw - mx * 2 - S(92), S(32),
                                 hwnd, reinterpret_cast<HMENU>(IDE_NAME), ctx->hInstance, nullptr);
    ApplyFont(es.edtName, es.font);
    y += S(44);

    mkLabel(L"触发方式:", mx, y, S(86), S(32), true);
    es.rdoChNone = CreateWindowExW(0, L"BUTTON", L"免按直触", WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                   mx + S(92), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_NONE), ctx->hInstance, nullptr);
    es.rdoChGreen = CreateWindowExW(0, L"BUTTON", L"按住绿键", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                    mx + S(192), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_GREEN), ctx->hInstance, nullptr);
    es.rdoChYellow = CreateWindowExW(0, L"BUTTON", L"按住黄键", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                     mx + S(292), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_YELLOW), ctx->hInstance, nullptr);
    es.rdoChRed = CreateWindowExW(0, L"BUTTON", L"按住红键", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                  mx + S(392), y, S(94), S(34), hwnd, reinterpret_cast<HMENU>(IDE_CH_RED), ctx->hInstance, nullptr);
    for (HWND h : {es.rdoChNone, es.rdoChGreen, es.rdoChYellow, es.rdoChRed}) ApplyFont(h, es.font);
    HWND chSel = es.rdoChNone;
    if (es.draft.triggerChannel == TriggerChannel::Green) chSel = es.rdoChGreen;
    else if (es.draft.triggerChannel == TriggerChannel::Yellow) chSel = es.rdoChYellow;
    else if (es.draft.triggerChannel == TriggerChannel::Red) chSel = es.rdoChRed;
    SendMessageW(chSel, BM_SETCHECK, BST_CHECKED, 0);
    y += S(46);

    mkLabel(L"手指数量:", mx, y, S(86), S(32), true);
    es.rdoF1 = CreateWindowExW(0, L"BUTTON", L"1 指", WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(92), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_1), ctx->hInstance, nullptr);
    es.rdoF2 = CreateWindowExW(0, L"BUTTON", L"2 指", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(168), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_2), ctx->hInstance, nullptr);
    es.rdoF3 = CreateWindowExW(0, L"BUTTON", L"3 指", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(244), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_3), ctx->hInstance, nullptr);
    es.rdoF4 = CreateWindowExW(0, L"BUTTON", L"4 指", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                               mx + S(320), y, S(70), S(34), hwnd, reinterpret_cast<HMENU>(IDE_FINGER_4), ctx->hInstance, nullptr);
    for (HWND h : {es.rdoF1, es.rdoF2, es.rdoF3, es.rdoF4}) ApplyFont(h, es.font);
    HWND fSel = es.rdoF2;
    if (es.draft.fingerCount == 1) fSel = es.rdoF1;
    else if (es.draft.fingerCount == 3) fSel = es.rdoF3;
    else if (es.draft.fingerCount == 4) fSel = es.rdoF4;
    SendMessageW(fSel, BM_SETCHECK, BST_CHECKED, 0);
    y += S(46);

    const int leftW = S(392);
    mkLabel(L"手势类型:", mx, y, S(86), S(32), true);
    es.rdoKindDir = CreateWindowExW(0, L"BUTTON", L"方向", WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                    mx + S(92), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_DIR), ctx->hInstance, nullptr);
    es.rdoKindBuiltin = CreateWindowExW(0, L"BUTTON", L"图形", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                        mx + S(153), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_BUILTIN), ctx->hInstance, nullptr);
    es.rdoKindCustom = CreateWindowExW(0, L"BUTTON", L"录制", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                       mx + S(214), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_CUSTOM), ctx->hInstance, nullptr);
    es.rdoKindTap = CreateWindowExW(0, L"BUTTON", L"单击", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                    mx + S(275), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_TAP), ctx->hInstance, nullptr);
    es.rdoKindDoubleTap = CreateWindowExW(0, L"BUTTON", L"双击", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                          mx + S(336), y, S(56), S(34), hwnd, reinterpret_cast<HMENU>(IDE_KIND_DOUBLETAP), ctx->hInstance, nullptr);
    for (HWND h : {es.rdoKindDir, es.rdoKindBuiltin, es.rdoKindCustom, es.rdoKindTap, es.rdoKindDoubleTap}) ApplyFont(h, es.font);
    HWND kSel = es.rdoKindDir;
    if (es.draft.kind == GestureKind::BuiltinShape) kSel = es.rdoKindBuiltin;
    else if (es.draft.kind == GestureKind::CustomShape) kSel = es.rdoKindCustom;
    else if (es.draft.kind == GestureKind::Tap) kSel = es.rdoKindTap;
    else if (es.draft.kind == GestureKind::DoubleTap) kSel = es.rdoKindDoubleTap;
    SendMessageW(kSel, BM_SETCHECK, BST_CHECKED, 0);

    const int canvasX = mx + leftW + S(16);
    const int canvasW = cw - canvasX - mx;
    const int canvasH = S(156);
    es.recCanvas = CreateWindowExW(0, kRecordCanvasClass, L"", WS_CHILD | WS_VISIBLE,
                                   canvasX, y, canvasW, canvasH,
                                   hwnd, reinterpret_cast<HMENU>(IDE_REC_CANVAS), ctx->hInstance, nullptr);
    SetWindowLongPtrW(es.recCanvas, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&es));

    y += S(46);
    es.cmbDir = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                mx + S(92), y, S(252), S(260), hwnd, reinterpret_cast<HMENU>(IDE_CMB_DIR), ctx->hInstance, nullptr);
    ApplyFont(es.cmbDir, es.font);
    for (int i = 0; i < kDirectionCount; ++i) {
        SendMessageW(es.cmbDir, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(DirectionDisplayName(static_cast<DirectionType>(i)).c_str()));
    }
    SendMessageW(es.cmbDir, CB_SETCURSEL, static_cast<WPARAM>(es.draft.direction), 0);

    es.cmbBuiltin = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
                                    mx + S(92), y, S(156), S(240), hwnd, reinterpret_cast<HMENU>(IDE_CMB_BUILTIN), ctx->hInstance, nullptr);
    ApplyFont(es.cmbBuiltin, es.font);
    for (int i = 0; i < kBuiltinShapeCount; ++i) {
        SendMessageW(es.cmbBuiltin, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(BuiltinShapeDisplayName(static_cast<BuiltinShapeType>(i)).c_str()));
    }
    SendMessageW(es.cmbBuiltin, CB_SETCURSEL, static_cast<WPARAM>(es.draft.builtinShape), 0);

    es.chkReverse = CreateWindowExW(0, L"BUTTON", L"反向绘制", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                                    mx + S(256), y + S(2), S(90), S(28), hwnd, reinterpret_cast<HMENU>(IDE_CHK_REVERSE), ctx->hInstance, nullptr);
    ApplyFont(es.chkReverse, es.font);
    SendMessageW(es.chkReverse, BM_SETCHECK, es.draft.reverseShape ? BST_CHECKED : BST_UNCHECKED, 0);

    es.btnClearRec = CreateWindowExW(0, L"BUTTON", L"清空重录", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                     mx + S(92), y, S(120), S(36), hwnd, reinterpret_cast<HMENU>(IDE_BTN_CLEAR_REC), ctx->hInstance, nullptr);
    ApplyFont(es.btnClearRec, es.font);

    y += S(48);
    es.lblRecInfo = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE,
                                    mx, y, leftW, S(56), hwnd, reinterpret_cast<HMENU>(IDE_REC_INFO), ctx->hInstance, nullptr);
    ApplyFont(es.lblRecInfo, es.font);
    y += S(76);

    mkLabel(L"生效范围:", mx, y, S(86), S(32), true);
    es.rdoScopeGlobal = CreateWindowExW(0, L"BUTTON", L"全局生效", WS_CHILD | WS_VISIBLE | WS_GROUP | WS_TABSTOP | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                        mx + S(92), y, S(100), S(34), hwnd, reinterpret_cast<HMENU>(IDE_SCOPE_GLOBAL), ctx->hInstance, nullptr);
    es.rdoScopeApp = CreateWindowExW(0, L"BUTTON", L"仅指定进程", WS_CHILD | WS_VISIBLE | BS_AUTORADIOBUTTON | BS_PUSHLIKE,
                                     mx + S(200), y, S(116), S(34), hwnd, reinterpret_cast<HMENU>(IDE_SCOPE_APP), ctx->hInstance, nullptr);
    ApplyFont(es.rdoScopeGlobal, es.font);
    ApplyFont(es.rdoScopeApp, es.font);
    const bool hasProc = !es.draft.targetProcess.empty();
    SendMessageW(hasProc ? es.rdoScopeApp : es.rdoScopeGlobal, BM_SETCHECK, BST_CHECKED, 0);

    es.cmbProc = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWN | WS_VSCROLL | CBS_AUTOHSCROLL,
                                 mx + S(328), y + S(1), cw - mx - (mx + S(328)) - S(76), S(260),
                                 hwnd, reinterpret_cast<HMENU>(IDE_CMB_PROCESS), ctx->hInstance, nullptr);
    ApplyFont(es.cmbProc, es.font);
    PopulateProcessCombo(&es, es.draft.targetProcess);

    es.btnRefreshProc = CreateWindowExW(0, L"BUTTON", L"刷新", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                        cw - mx - S(68), y, S(68), S(34),
                                        hwnd, reinterpret_cast<HMENU>(IDE_BTN_REFRESH_PROC), ctx->hInstance, nullptr);
    ApplyFont(es.btnRefreshProc, es.font);
    y += S(48);

    mkLabel(L"触发动作:", mx, y, S(86), S(32), true);
    es.cmbAction = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                   mx + S(92), y, S(280), S(300), hwnd, reinterpret_cast<HMENU>(IDE_CMB_ACTION), ctx->hInstance, nullptr);
    ApplyFont(es.cmbAction, es.font);
    for (int i = 0; i < kActionTypeCount; ++i) {
        SendMessageW(es.cmbAction, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(ActionTypeDisplayName(static_cast<ActionType>(i)).c_str()));
    }
    SendMessageW(es.cmbAction, CB_SETCURSEL, static_cast<WPARAM>(es.draft.actionType), 0);
    y += S(46);

    es.lblQuickHk = mkLabel(L"常用快选:", mx, y, S(86), S(30), false);
    es.cmbQuickHk = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                                    mx + S(92), y + S(1), cw - mx * 2 - S(92), S(300),
                                    hwnd, reinterpret_cast<HMENU>(IDE_CMB_QUICK_HK), ctx->hInstance, nullptr);
    ApplyFont(es.cmbQuickHk, es.font);
    SendMessageW(es.cmbQuickHk, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"— 快速填充常用快捷键 —"));
    for (const auto& qp : GetQuickHotkeyPresets()) {
        SendMessageW(es.cmbQuickHk, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(qp.label));
    }
    SendMessageW(es.cmbQuickHk, CB_SETCURSEL, 0, 0);
    const int hkRowY = y + S(40);

    es.chkCtrl = CreateWindowExW(0, L"BUTTON", L"Ctrl", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                 mx + S(92), hkRowY, S(68), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_CTRL), ctx->hInstance, nullptr);
    es.chkAlt = CreateWindowExW(0, L"BUTTON", L"Alt", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                mx + S(166), hkRowY, S(68), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_ALT), ctx->hInstance, nullptr);
    es.chkShift = CreateWindowExW(0, L"BUTTON", L"Shift", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                  mx + S(240), hkRowY, S(68), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_SHIFT), ctx->hInstance, nullptr);
    es.chkWin = CreateWindowExW(0, L"BUTTON", L"Win", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX | BS_PUSHLIKE,
                                mx + S(314), hkRowY, S(68), S(38), hwnd, reinterpret_cast<HMENU>(IDE_CHK_WIN), ctx->hInstance, nullptr);
    for (HWND h : {es.chkCtrl, es.chkAlt, es.chkShift, es.chkWin}) ApplyFont(h, es.font);
    SendMessageW(es.chkCtrl, BM_SETCHECK, es.draft.hotkey.ctrl ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es.chkAlt, BM_SETCHECK, es.draft.hotkey.alt ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es.chkShift, BM_SETCHECK, es.draft.hotkey.shift ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(es.chkWin, BM_SETCHECK, es.draft.hotkey.win ? BST_CHECKED : BST_UNCHECKED, 0);

    const int btnCapW = S(96);
    const int vkX = mx + S(392);
    const int vkW = std::max(S(110), cw - mx - vkX - btnCapW - S(8));
    es.cmbVk = CreateWindowExW(0, L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
                               vkX, hkRowY + S(3), vkW, S(300),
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

    es.btnCaptureKey = CreateWindowExW(0, L"BUTTON", L"键盘捕获", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                       cw - mx - btnCapW, hkRowY, btnCapW, S(38),
                                       hwnd, reinterpret_cast<HMENU>(IDE_BTN_CAPTURE_KEY), ctx->hInstance, nullptr);
    ApplyFont(es.btnCaptureKey, es.font);

    es.lblHkPreview = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
                                      mx + S(92), hkRowY + S(46), cw - mx * 2 - S(92), S(28),
                                      hwnd, reinterpret_cast<HMENU>(IDE_LBL_HK_PREVIEW), ctx->hInstance, nullptr);
    ApplyFont(es.lblHkPreview, es.fontBold);

    es.lblCmdPath = mkLabel(L"程序路径:", mx, y, S(86), S(32), false);
    es.edtCmdPath = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", es.draft.commandPath.c_str(),
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    mx + S(92), y, cw - mx * 2 - S(92) - S(86), S(32),
                                    hwnd, reinterpret_cast<HMENU>(IDE_EDT_CMD_PATH), ctx->hInstance, nullptr);
    es.btnBrowse = CreateWindowExW(0, L"BUTTON", L"浏览...", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   cw - mx - S(78), y, S(78), S(32),
                                   hwnd, reinterpret_cast<HMENU>(IDE_BTN_BROWSE), ctx->hInstance, nullptr);
    es.lblCmdArgs = mkLabel(L"启动参数:", mx, y + S(42), S(86), S(32), false);
    es.edtCmdArgs = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", es.draft.commandArgs.c_str(),
                                    WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                    mx + S(92), y + S(42), cw - mx * 2 - S(92), S(32),
                                    hwnd, reinterpret_cast<HMENU>(IDE_EDT_CMD_ARGS), ctx->hInstance, nullptr);
    ApplyFont(es.edtCmdPath, es.font);
    ApplyFont(es.btnBrowse, es.font);
    ApplyFont(es.edtCmdArgs, es.font);

    const int btnY = ch - S(54);
    es.btnSave = CreateWindowExW(0, L"BUTTON", L"保存规则", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                                 cw - mx - S(236), btnY, S(112), S(38),
                                 hwnd, reinterpret_cast<HMENU>(IDOK), ctx->hInstance, nullptr);
    es.btnCancel = CreateWindowExW(0, L"BUTTON", L"取消", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   cw - mx - S(112), btnY, S(112), S(38),
                                   hwnd, reinterpret_cast<HMENU>(IDCANCEL), ctx->hInstance, nullptr);
    ApplyFont(es.btnSave, es.fontBold);
    ApplyFont(es.btnCancel, es.font);

    UpdateEditorVisibilityAndPreview(&es);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);

    MSG msg = {};
    while (!es.closed) {
        const BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
        if (ret == 0) {
            PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        if (ret < 0) {
            break;
        }
        if (es.capturingKey && (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN)) {
            ApplyCapturedKey(&es, msg.wParam);
            continue;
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

    ctx->globalRulesPausedByEditor = false;
    ctx->editorAllowsChannelRecording = false;
    ctx->ruleEditorHwnd = nullptr;
    g_liveEditorForStroke = nullptr;

    if (es.saved) {
        inOutRule = es.draft;
        return true;
    }
    return false;
}

void NotifyEditorRawStroke(AppContext* ctx,
                           const CompletedStroke& stroke,
                           const std::vector<Point2D>& liveCentroid,
                           int liveCount) {
    if (!ctx || !g_liveEditorForStroke || !g_liveEditorForStroke->hwnd) return;
    if (SendMessageW(g_liveEditorForStroke->rdoKindCustom, BM_GETCHECK, 0, 0) != BST_CHECKED) {
        return;
    }

    const int minFingers = ctx->editorAllowsChannelRecording ? 1 : 2;
    if (!stroke.points.empty() && stroke.fingerCount >= minFingers) {
        g_liveEditorForStroke->recordedPreview = stroke.points;
        g_liveEditorForStroke->liveRawPreview.clear();
        UpdateEditorRecInfo(g_liveEditorForStroke);
        InvalidateRect(g_liveEditorForStroke->recCanvas, nullptr, FALSE);
    } else if (!liveCentroid.empty() && liveCount >= minFingers) {
        g_liveEditorForStroke->liveRawPreview = liveCentroid;
        InvalidateRect(g_liveEditorForStroke->recCanvas, nullptr, FALSE);
    } else if (!g_liveEditorForStroke->liveRawPreview.empty() && liveCount == 0) {
        g_liveEditorForStroke->liveRawPreview.clear();
        InvalidateRect(g_liveEditorForStroke->recCanvas, nullptr, FALSE);
    }
}

} // namespace touchkey
