#pragma once

#include "app_state.h"
#include "ui_draw.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <commctrl.h>

#include <string>
#include <vector>

namespace touchkey {

constexpr wchar_t kSettingsClass[] = L"TouchKey_Settings_Window";
constexpr wchar_t kDiagCanvasClass[] = L"TouchKey_Diag_Canvas";
constexpr wchar_t kScopeTabsClass[] = L"TouchKey_ScopeTabs_Bar";
constexpr wchar_t kEditorClass[] = L"TouchKey_RuleEditor_Window";
constexpr wchar_t kRecordCanvasClass[] = L"TouchKey_Record_Canvas";
constexpr wchar_t kSysGesturesClass[] = L"TouchKey_SysGestures_Window";
constexpr wchar_t kPresetsDialogClass[] = L"TouchKey_Presets_Window";

constexpr wchar_t kDefaultRulesHint[] =
    L"提示：左侧滑选复选框；长按行或拖右侧 ≡ 调序；开关可点按或横滑";

constexpr UINT_PTR kRowDragHoldTimerId = 7101;
constexpr UINT_PTR kRowDragScrollTimerId = 7102;
constexpr UINT kRowDragHoldMs = 260;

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
    IDC_BTN_DUPLICATE = 1019,
    IDC_BTN_MORE = 1020,
};

struct ScopeTabItem {
    std::wstring key;   // L"__ALL__", L"" (global), or lowercase process exe
    std::wstring label;
    RECT rc = {};
    bool isChannelFilter = false;
    int channelFilterVal = -1; // -1=all, 0=none, 1=green, 2=yellow, 3=red
};

enum class RowTouchMode {
    None,
    Armed,
    TouchScrolling,
    Dragging,
};

struct SettingsUiState {
    AppContext* ctx = nullptr;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    HFONT fontBold = nullptr;
    HFONT fontSmall = nullptr;
    HBRUSH bgCardBrush = nullptr;
    UINT dpi = 96;
    UiPalette palette;
    bool updatingList = false;
    bool autostartCached = false;
    size_t checkedRowCount = 0;

    RECT topCardRc = {};
    RECT leftCardRc = {};

    HWND chkEnabled = nullptr;
    HWND chkToast = nullptr;
    HWND chkAutostart = nullptr;
    HWND chkTriggerBar = nullptr;
    HWND btnElevate = nullptr;
    HWND btnCheatSheet = nullptr;
    HWND btnTouchSettings = nullptr;
    HWND btnMore = nullptr;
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
    HWND btnDuplicate = nullptr;
    HWND btnDelete = nullptr;
    HWND btnTest = nullptr;
    HWND diagCanvas = nullptr;

    // Scope & channel filter pills + displayed row -> config.rules index mapping
    std::wstring activeScopeKey = L"__ALL__";
    int activeChannelFilter = -1; // -1=all, 0=direct, 1=green, 2=yellow, 3=red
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

inline int Dpi(UINT dpi, int val) {
    return MulDiv(val, static_cast<int>(dpi), 96);
}

inline HFONT CreateUiFont(UINT dpi, int ptHeight, int weight) {
    return CreateFontW(-MulDiv(ptHeight, static_cast<int>(dpi), 72), 0, 0, 0, weight,
                       FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                       CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE,
                       L"Microsoft YaHei UI");
}

inline void ApplyFont(HWND hwnd, HFONT font) {
    if (hwnd && font) {
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    }
}

inline std::wstring GetWindowTextStr(HWND hwnd) {
    if (!hwnd) return {};
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hwnd, s.data(), len + 1);
    return s;
}

// rules_listview.cpp
void ConfigureListViewTouchInput(HWND hwnd);
LRESULT CALLBACK RulesListSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam,
                                       UINT_PTR uIdSubclass, DWORD_PTR dwRefData);
LRESULT CALLBACK ScopeTabsProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
void RebuildScopeTabs(SettingsUiState* st);
void PopulateRulesList(SettingsUiState* st);
void UpdateDeleteButtonLabel(SettingsUiState* st);
std::vector<int> GetCheckedVisibleRows(SettingsUiState* st);
bool TryGetRuleIndexForRow(SettingsUiState* st, int row, size_t& outRuleIdx);
void SelectSingleRuleRow(HWND lv, int row);
int GetListViewHeaderBottom(HWND lv);
void DrawRuleToggleSwitch(HDC hdc, const RECT& cellRc, bool enabled, UINT dpi);
void DrawRuleDragHandle(HDC hdc, const RECT& cellRc, bool active, UINT dpi, bool darkMode);
void ApplyListViewTheme(SettingsUiState* st);

// rule_editor_dialog.cpp
bool ShowRuleEditorModal(AppContext* ctx, HWND parentHwnd, bool isEdit, int editIndex,
                         GestureRule& inOutRule, int themeMode);

// presets_and_sys_dialogs.cpp
bool OpenPresetsPickerDialog(AppContext* ctx, HWND parentHwnd, int themeMode);

} // namespace touchkey
