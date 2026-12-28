#include "settings_internal.h"
#include "action_executor.h"
#include "config.h"
#include "presets.h"
#include "str_util.h"
#include "ui_draw.h"

#include <algorithm>
#include <cmath>
#include <map>

namespace touchkey {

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
    st->checkedRowCount = checked.size();
    if (checked.empty()) {
        SetWindowTextW(st->btnDelete, L"删除");
    } else {
        const std::wstring txt = L"删除 (" + std::to_wstring(checked.size()) + L")";
        SetWindowTextW(st->btnDelete, txt.c_str());
    }
    InvalidateRect(st->btnDelete, nullptr, FALSE);
}

void ApplyListViewTheme(SettingsUiState* st) {
    if (!st || !st->lvRules) return;
    ListView_SetBkColor(st->lvRules, st->palette.listBg);
    ListView_SetTextBkColor(st->lvRules, st->palette.listBg);
    ListView_SetTextColor(st->lvRules, st->palette.textPrimary);
    InvalidateRect(st->lvRules, nullptr, TRUE);
    if (st->scopeTabsHwnd) {
        InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
    }
}

namespace {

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
        }
        return true;
    }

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

void SelectScopeTabAtPoint(SettingsUiState* st, int x, int y) {
    if (!st) return;
    for (const auto& tab : st->scopeTabs) {
        if (x >= tab.rc.left && x <= tab.rc.right && y >= tab.rc.top && y <= tab.rc.bottom) {
            if (tab.isChannelFilter) {
                if (st->activeChannelFilter != tab.channelFilterVal) {
                    st->activeChannelFilter = tab.channelFilterVal;
                    PopulateRulesList(st);
                }
            } else {
                if (st->activeScopeKey != tab.key) {
                    st->activeScopeKey = tab.key;
                    PopulateRulesList(st);
                }
            }
            if (st->scopeTabsHwnd) {
                InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
            }
            return;
        }
    }
}

} // namespace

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
        0x00000001UL | 0x00000008UL | 0x00000010UL |
        0x00010000UL | 0x00080000UL | 0x00100000UL;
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
        if (st) st->lastPointerMsgMs = GetTickCount64();
        if (HandleRulesListUp(hwnd, st, true, GET_POINTERID_WPARAM(wParam), true)) {
            return 0;
        }
        break;
    case WM_LBUTTONDBLCLK: {
        if (IsSynthesizedTouchMouse() && st && (GetTickCount64() - st->lastPointerMsgMs) < 600ULL) {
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
        if (IsSynthesizedTouchMouse()) {
            if (st && (st->swipeSelecting || st->switchDragging ||
                       st->rowTouchMode != RowTouchMode::None ||
                       (GetTickCount64() - st->lastPointerMsgMs) < 600ULL)) {
                return 0;
            }
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        if (HandleRulesListDown(hwnd, st, pt, false, 0)) {
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE: {
        if (IsSynthesizedTouchMouse()) {
            if (st && (st->swipeSelecting || st->switchDragging ||
                       st->rowTouchMode != RowTouchMode::None ||
                       (GetTickCount64() - st->lastPointerMsgMs) < 600ULL)) {
                return 0;
            }
        }
        POINT pt = {static_cast<int>(static_cast<short>(LOWORD(lParam))),
                    static_cast<int>(static_cast<short>(HIWORD(lParam)))};
        if (HandleRulesListMove(hwnd, st, pt, false, 0)) {
            return 0;
        }
        break;
    }
    case WM_LBUTTONUP:
        if (IsSynthesizedTouchMouse()) {
            if (st && (st->swipeSelecting || st->switchDragging ||
                       st->rowTouchMode != RowTouchMode::None ||
                       (GetTickCount64() - st->lastPointerMsgMs) < 600ULL)) {
                return 0;
            }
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

void DrawRuleDragHandle(HDC hdc, const RECT& cellRc, bool active, UINT dpi, bool darkMode) {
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
    const Gdiplus::Color col = active
        ? Gdiplus::Color(255, 59, 130, 246)
        : (darkMode ? Gdiplus::Color(255, 148, 163, 184) : Gdiplus::Color(255, 148, 163, 184));
    Gdiplus::Pen pen(col, std::max(1.8f, 2.0f * sc));
    pen.SetStartCap(Gdiplus::LineCapRound);
    pen.SetEndCap(Gdiplus::LineCapRound);
    g.DrawLine(&pen, x0, cy - dy, x1, cy - dy);
    g.DrawLine(&pen, x0, cy, x1, cy);
    g.DrawLine(&pen, x0, cy + dy, x1, cy + dy);
}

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

    st->scopeTabs.push_back({L"__ALL__", L"全部 (" + std::to_wstring(rules.size()) + L")", {}, false, -1});
    st->scopeTabs.push_back({L"", L"全局 (" + std::to_wstring(globalCount) + L")", {}, false, -1});
    for (const auto& kv : appCounts) {
        st->scopeTabs.push_back({kv.first, kv.first + L" (" + std::to_wstring(kv.second) + L")", {}, false, -1});
    }

    bool activeExists = false;
    for (const auto& t : st->scopeTabs) {
        if (!t.isChannelFilter && t.key == st->activeScopeKey) {
            activeExists = true;
            break;
        }
    }
    if (!activeExists) {
        st->activeScopeKey = L"__ALL__";
        st->scopeScrollX = 0;
    }

    // Channel filter pills appended cleanly after a visual divider
    st->scopeTabs.push_back({L"__CH_ALL__", L"全通道", {}, true, -1});
    st->scopeTabs.push_back({L"__CH_G__", L"绿", {}, true, static_cast<int>(TriggerChannel::Green)});
    st->scopeTabs.push_back({L"__CH_Y__", L"黄", {}, true, static_cast<int>(TriggerChannel::Yellow)});
    st->scopeTabs.push_back({L"__CH_R__", L"红", {}, true, static_cast<int>(TriggerChannel::Red)});
    st->scopeTabs.push_back({L"__CH_N__", L"免按", {}, true, static_cast<int>(TriggerChannel::None)});

    if (st->scopeTabsHwnd) {
        InvalidateRect(st->scopeTabsHwnd, nullptr, FALSE);
    }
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
    const bool showAllScope = (st->activeScopeKey == L"__ALL__");

    for (size_t i = 0; i < rules.size(); ++i) {
        const auto& r = rules[i];
        const std::wstring proc = ToLowerTrim(r.targetProcess);
        if (!showAllScope && proc != st->activeScopeKey) {
            continue;
        }
        if (st->activeChannelFilter >= 0 && static_cast<int>(r.triggerChannel) != st->activeChannelFilter) {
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
        if (showAllScope && !proc.empty()) {
            actionTxt += L"  [" + proc + L"]";
        }
        ListView_SetItemText(st->lvRules, row, 2, const_cast<LPWSTR>(actionTxt.c_str()));
        ListView_SetItemText(st->lvRules, row, 3, const_cast<LPWSTR>(L""));
        ListView_SetItemText(st->lvRules, row, 4, const_cast<LPWSTR>(L""));
        ListView_SetCheckState(st->lvRules, row, FALSE);
    }

    if (prevSel >= 0 && static_cast<size_t>(prevSel) < st->displayedRuleIndices.size()) {
        ListView_SetItemState(st->lvRules, prevSel, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
    }
    st->updatingList = false;
    UpdateDeleteButtonLabel(st);
}

LRESULT CALLBACK ScopeTabsProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<SettingsUiState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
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
            const COLORREF bgRef = st ? st->palette.cardBg : RGB(255, 255, 255);
            g.Clear(Gdiplus::Color(255, GetRValue(bgRef), GetGValue(bgRef), GetBValue(bgRef)));

            if (st) {
                const bool dark = st->palette.dark;
                const float sc = static_cast<float>(st->dpi) / 96.0f;
                Gdiplus::FontFamily ff(L"Microsoft YaHei UI");
                Gdiplus::Font labelFont(&ff, 11.5f * sc, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
                Gdiplus::Font activeFont(&ff, 11.5f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
                Gdiplus::Font prefixFont(&ff, 11.0f * sc, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

                Gdiplus::StringFormat sf;
                sf.SetAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                sf.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);

                const float prefixW = 38.0f * sc;
                Gdiplus::SolidBrush prefixBr(dark ? Gdiplus::Color(255, 148, 163, 184)
                                                  : Gdiplus::Color(255, 100, 116, 139));
                Gdiplus::StringFormat leftSf;
                leftSf.SetAlignment(Gdiplus::StringAlignmentNear);
                leftSf.SetLineAlignment(Gdiplus::StringAlignmentCenter);
                g.DrawString(L"筛选:", -1, &prefixFont,
                             Gdiplus::RectF(0.0f, 0.0f, prefixW, static_cast<float>(h)), &leftSf, &prefixBr);

                const float clipX = prefixW + 2.0f * sc;
                g.SetClip(Gdiplus::RectF(clipX, 0.0f, std::max(10.0f, static_cast<float>(w) - clipX), static_cast<float>(h)));

                const float pillH = std::min(static_cast<float>(h) - 4.0f * sc, 28.0f * sc);
                const float pillY = (static_cast<float>(h) - pillH) * 0.5f;
                const float gap = 6.0f * sc;
                const float padX = 10.0f * sc;

                float totalW = 0.0f;
                std::vector<float> tabWidths(st->scopeTabs.size(), 44.0f * sc);
                for (size_t i = 0; i < st->scopeTabs.size(); ++i) {
                    const auto& tab = st->scopeTabs[i];
                    const bool active = tab.isChannelFilter
                        ? (st->activeChannelFilter == tab.channelFilterVal)
                        : (st->activeScopeKey == tab.key);
                    Gdiplus::RectF bound;
                    g.MeasureString(tab.label.c_str(), -1, active ? &activeFont : &labelFont,
                                    Gdiplus::PointF(0, 0), &bound);
                    const float minW = tab.isChannelFilter ? (34.0f * sc) : (52.0f * sc);
                    tabWidths[i] = std::max(minW, bound.Width + padX * 1.8f);
                    if (i > 0 && tab.isChannelFilter && !st->scopeTabs[i - 1].isChannelFilter) {
                        totalW += 12.0f * sc;
                    }
                    totalW += tabWidths[i] + (i > 0 ? gap : 0.0f);
                }

                const float availW = std::max(10.0f, static_cast<float>(w) - clipX);
                st->scopeMaxScrollX = std::max(0, static_cast<int>(std::ceil(totalW - availW + 6.0f * sc)));
                st->scopeScrollX = std::clamp(st->scopeScrollX, 0, st->scopeMaxScrollX);

                float x = clipX - static_cast<float>(st->scopeScrollX);
                for (size_t i = 0; i < st->scopeTabs.size(); ++i) {
                    const auto& tab = st->scopeTabs[i];
                    if (i > 0 && tab.isChannelFilter && !st->scopeTabs[i - 1].isChannelFilter) {
                        const float divX = x + 3.0f * sc;
                        Gdiplus::Pen sepPen(dark ? Gdiplus::Color(255, 71, 85, 105)
                                                 : Gdiplus::Color(255, 203, 213, 225), 1.0f);
                        g.DrawLine(&sepPen, divX, pillY + 4.0f * sc, divX, pillY + pillH - 4.0f * sc);
                        x += 12.0f * sc;
                    }

                    const float tw = tabWidths[i];
                    const bool active = tab.isChannelFilter
                        ? (st->activeChannelFilter == tab.channelFilterVal)
                        : (st->activeScopeKey == tab.key);
                    st->scopeTabs[i].rc = {
                        static_cast<LONG>(std::floor(x)),
                        static_cast<LONG>(std::floor(pillY)),
                        static_cast<LONG>(std::ceil(x + tw)),
                        static_cast<LONG>(std::ceil(pillY + pillH))
                    };

                    Gdiplus::Color fillCol = dark ? Gdiplus::Color(255, 51, 65, 85) : Gdiplus::Color(255, 241, 245, 249);
                    Gdiplus::Color borderCol = dark ? Gdiplus::Color(255, 71, 85, 105) : Gdiplus::Color(255, 226, 232, 240);
                    Gdiplus::Color txtCol = dark ? Gdiplus::Color(255, 226, 232, 240) : Gdiplus::Color(255, 51, 65, 85);

                    if (active) {
                        if (tab.isChannelFilter && tab.channelFilterVal == static_cast<int>(TriggerChannel::Green)) {
                            fillCol = Gdiplus::Color(255, 22, 163, 74);
                        } else if (tab.isChannelFilter && tab.channelFilterVal == static_cast<int>(TriggerChannel::Yellow)) {
                            fillCol = Gdiplus::Color(255, 217, 119, 6);
                        } else if (tab.isChannelFilter && tab.channelFilterVal == static_cast<int>(TriggerChannel::Red)) {
                            fillCol = Gdiplus::Color(255, 220, 38, 38);
                        } else {
                            fillCol = Gdiplus::Color(255, 37, 99, 235);
                        }
                        borderCol = fillCol;
                        txtCol = Gdiplus::Color(255, 255, 255, 255);
                    }

                    Gdiplus::GraphicsPath pill;
                    AddRoundedRectPath(pill, x, pillY, tw, pillH, pillH * 0.5f);
                    Gdiplus::SolidBrush fillBr(fillCol);
                    g.FillPath(&fillBr, &pill);
                    if (!active) {
                        Gdiplus::Pen borderPen(borderCol, 1.0f);
                        g.DrawPath(&borderPen, &pill);
                    }
                    Gdiplus::SolidBrush txtBr(txtCol);
                    g.DrawString(tab.label.c_str(), -1, active ? &activeFont : &labelFont,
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

} // namespace touchkey
