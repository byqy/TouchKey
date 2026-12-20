#include "presets.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <cwctype>
#include <string>

namespace touchkey {

namespace {

std::wstring ToLowerAscii(const std::wstring& s) {
    std::wstring out = s;
    for (auto& ch : out) {
        ch = static_cast<wchar_t>(std::towlower(ch));
    }
    return out;
}

GestureRule MakeEdgeRule(const wchar_t* name, EdgeGestureType edge, HotkeySpec hk) {
    GestureRule r;
    r.name = name;
    r.enabled = true;
    r.fingerCount = 1;
    r.kind = GestureKind::EdgeNavigation;
    r.edgeGesture = edge;
    r.actionType = ActionType::Hotkey;
    r.hotkey = hk;
    return r;
}

GestureRule MakeChannelShapeRule(const wchar_t* name,
                                 TriggerChannel ch,
                                 BuiltinShapeType shape,
                                 bool reversed,
                                 HotkeySpec hk,
                                 ActionType act = ActionType::Hotkey) {
    GestureRule r;
    r.name = name;
    r.enabled = true;
    r.fingerCount = 1;
    r.triggerChannel = ch;
    r.kind = GestureKind::BuiltinShape;
    r.builtinShape = shape;
    r.reverseShape = reversed;
    r.actionType = act;
    r.hotkey = hk;
    return r;
}

GestureRule MakeChannelDirRule(const wchar_t* name,
                               TriggerChannel ch,
                               DirectionType dir,
                               ActionType act,
                               HotkeySpec hk = {}) {
    GestureRule r;
    r.name = name;
    r.enabled = true;
    r.fingerCount = 1;
    r.triggerChannel = ch;
    r.kind = GestureKind::Direction;
    r.direction = dir;
    r.actionType = act;
    r.hotkey = hk;
    return r;
}

} // namespace

const std::vector<QuickHotkeyPreset>& GetQuickHotkeyPresets() {
    static const std::vector<QuickHotkeyPreset> kPresets = {
        {L"复制 (Ctrl + C)", {true, false, false, false, 'C'}},
        {L"粘贴 (Ctrl + V)", {true, false, false, false, 'V'}},
        {L"剪切 (Ctrl + X)", {true, false, false, false, 'X'}},
        {L"撤销 (Ctrl + Z)", {true, false, false, false, 'Z'}},
        {L"重做 (Ctrl + Y)", {true, false, false, false, 'Y'}},
        {L"全选 (Ctrl + A)", {true, false, false, false, 'A'}},
        {L"保存 (Ctrl + S)", {true, false, false, false, 'S'}},
        {L"区域截图 (Win + Shift + S)", {false, false, true, true, 'S'}},
        {L"关闭窗口 (Alt + F4)", {false, true, false, false, VK_F4}},
        {L"关闭标签页 (Ctrl + W)", {true, false, false, false, 'W'}},
        {L"恢复误关标签页 (Ctrl + Shift + T)", {true, false, true, false, 'T'}},
        {L"刷新 (F5)", {false, false, false, false, VK_F5}},
        {L"显示桌面 (Win + D)", {false, false, false, true, 'D'}},
        {L"任务视图 (Win + Tab)", {false, false, false, true, VK_TAB}},
        {L"切换应用 (Alt + Tab)", {false, true, false, false, VK_TAB}},
        {L"锁定屏幕 (Win + L)", {false, false, false, true, 'L'}},
        {L"返回 (浏览器后退)", {false, false, false, false, VK_BROWSER_BACK}},
        {L"播放/暂停", {false, false, false, false, VK_MEDIA_PLAY_PAUSE}},
        {L"方向键 上 (↑)", {false, false, false, false, VK_UP}},
        {L"方向键 下 (↓)", {false, false, false, false, VK_DOWN}},
        {L"方向键 左 (←)", {false, false, false, false, VK_LEFT}},
        {L"方向键 右 (→)", {false, false, false, false, VK_RIGHT}},
        {L"选区 上 (Shift + ↑)", {false, false, true, false, VK_UP}},
        {L"选区 下 (Shift + ↓)", {false, false, true, false, VK_DOWN}},
        {L"选区 左 (Shift + ←)", {false, false, true, false, VK_LEFT}},
        {L"选区 右 (Shift + →)", {false, false, true, false, VK_RIGHT}},
    };
    return kPresets;
}

const std::vector<PresetRuleTemplate>& GetCommonPresetCatalog() {
    static const std::vector<PresetRuleTemplate> kCatalog = {
        // 绿键 · 常用编辑与方向 (10 rules, defaultChecked=true)
        {L"绿键 · 常用编辑与方向", true, MakeChannelShapeRule(L"复制", TriggerChannel::Green, BuiltinShapeType::ShapeC, false, {true, false, false, false, 'C'})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelShapeRule(L"粘贴", TriggerChannel::Green, BuiltinShapeType::ShapeV, false, {true, false, false, false, 'V'})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelShapeRule(L"撤销", TriggerChannel::Green, BuiltinShapeType::ShapeZ, false, {true, false, false, false, 'Z'})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelShapeRule(L"重做", TriggerChannel::Green, BuiltinShapeType::ShapeZ, true, {true, false, false, false, 'Y'})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelShapeRule(L"保存", TriggerChannel::Green, BuiltinShapeType::ShapeS, false, {true, false, false, false, 'S'})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelShapeRule(L"手势说明悬浮窗", TriggerChannel::Green, BuiltinShapeType::ShapeO, false, {}, ActionType::ToggleCheatSheet)},
        {L"绿键 · 常用编辑与方向", true, MakeChannelDirRule(L"方向键 上", TriggerChannel::Green, DirectionType::Up, ActionType::Hotkey, {false, false, false, false, VK_UP})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelDirRule(L"方向键 下", TriggerChannel::Green, DirectionType::Down, ActionType::Hotkey, {false, false, false, false, VK_DOWN})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelDirRule(L"方向键 左", TriggerChannel::Green, DirectionType::Left, ActionType::Hotkey, {false, false, false, false, VK_LEFT})},
        {L"绿键 · 常用编辑与方向", true, MakeChannelDirRule(L"方向键 右", TriggerChannel::Green, DirectionType::Right, ActionType::Hotkey, {false, false, false, false, VK_RIGHT})},

        // 黄键 · 标签与选区截图 (8 rules, defaultChecked=true)
        {L"黄键 · 标签与选区截图", true, MakeChannelShapeRule(L"关闭标签页", TriggerChannel::Yellow, BuiltinShapeType::ShapeW, false, {true, false, false, false, 'W'})},
        {L"黄键 · 标签与选区截图", true, MakeChannelShapeRule(L"恢复误关标签页", TriggerChannel::Yellow, BuiltinShapeType::ShapeW, true, {true, false, true, false, 'T'})},
        {L"黄键 · 标签与选区截图", true, MakeChannelShapeRule(L"刷新页面", TriggerChannel::Yellow, BuiltinShapeType::ShapeO, false, {false, false, false, false, VK_F5})},
        {L"黄键 · 标签与选区截图", true, MakeChannelShapeRule(L"区域截图", TriggerChannel::Yellow, BuiltinShapeType::ShapeS, false, {false, false, true, true, 'S'})},
        {L"黄键 · 标签与选区截图", true, MakeChannelDirRule(L"选区 上 (Shift+↑)", TriggerChannel::Yellow, DirectionType::Up, ActionType::Hotkey, {false, false, true, false, VK_UP})},
        {L"黄键 · 标签与选区截图", true, MakeChannelDirRule(L"选区 下 (Shift+↓)", TriggerChannel::Yellow, DirectionType::Down, ActionType::Hotkey, {false, false, true, false, VK_DOWN})},
        {L"黄键 · 标签与选区截图", true, MakeChannelDirRule(L"选区 左 (Shift+←)", TriggerChannel::Yellow, DirectionType::Left, ActionType::Hotkey, {false, false, true, false, VK_LEFT})},
        {L"黄键 · 标签与选区截图", true, MakeChannelDirRule(L"选区 右 (Shift+→)", TriggerChannel::Yellow, DirectionType::Right, ActionType::Hotkey, {false, false, true, false, VK_RIGHT})},

        // 红键 · 窗口与系统控制 (4 rules, defaultChecked=true)
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"关闭当前窗口", TriggerChannel::Red, BuiltinShapeType::ShapeW, false, {false, true, false, false, VK_F4})},
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"锁定屏幕", TriggerChannel::Red, BuiltinShapeType::ShapeL, false, {false, false, false, true, 'L'})},
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"呼出/收起触摸键盘", TriggerChannel::Red, DirectionType::Up, ActionType::ToggleTouchKeyboard)},
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"呼出/收起虚拟触摸板", TriggerChannel::Red, DirectionType::Down, ActionType::ToggleVirtualTouchpad)},

        // 免按直触 · 手机边缘导航 (6 rules, defaultChecked=false)
        {L"免按直触 · 手机边缘导航", false, MakeEdgeRule(L"左边缘返回", EdgeGestureType::LeftSwipeRight, {false, false, false, false, VK_BROWSER_BACK})},
        {L"免按直触 · 手机边缘导航", false, MakeEdgeRule(L"右边缘返回", EdgeGestureType::RightSwipeLeft, {false, false, false, false, VK_BROWSER_BACK})},
        {L"免按直触 · 手机边缘导航", false, MakeEdgeRule(L"底边回桌面", EdgeGestureType::BottomSwipeUp, {false, false, false, true, 'D'})},
        {L"免按直触 · 手机边缘导航", false, MakeEdgeRule(L"底边停顿多任务", EdgeGestureType::BottomSwipeUpHold, {false, false, false, true, VK_TAB})},
        {L"免按直触 · 手机边缘导航", false, MakeEdgeRule(L"底边左滑切应用", EdgeGestureType::BottomSwipeLeft, {false, true, false, false, VK_TAB})},
        {L"免按直触 · 手机边缘导航", false, MakeEdgeRule(L"底边右滑反向切应用", EdgeGestureType::BottomSwipeRight, {false, true, true, false, VK_TAB})},
    };
    return kCatalog;
}

namespace {

bool SameGestureAndScope(const GestureRule& a, const GestureRule& b) {
    if (a.kind != b.kind ||
        a.triggerChannel != b.triggerChannel ||
        ToLowerAscii(a.targetProcess) != ToLowerAscii(b.targetProcess)) {
        return false;
    }
    if (a.kind == GestureKind::EdgeNavigation) {
        return a.edgeGesture == b.edgeGesture;
    }
    if (a.fingerCount != b.fingerCount) {
        return false;
    }
    if (a.kind == GestureKind::Direction) {
        return a.direction == b.direction;
    }
    if (a.kind == GestureKind::BuiltinShape) {
        return a.builtinShape == b.builtinShape && a.reverseShape == b.reverseShape;
    }
    return false;
}

} // namespace

bool HasSameGestureAndScope(const AppConfig& cfg, const GestureRule& candidate) {
    for (const auto& r : cfg.rules) {
        if (SameGestureAndScope(r, candidate)) {
            return true;
        }
    }
    return false;
}

size_t AddSelectedPresets(AppConfig& cfg,
                          const std::vector<size_t>& indices,
                          size_t& outSkipped,
                          bool replaceConflicts) {
    const auto& catalog = GetCommonPresetCatalog();
    size_t added = 0;
    outSkipped = 0;
    for (size_t idx : indices) {
        if (idx >= catalog.size()) {
            continue;
        }
        GestureRule r = catalog[idx].rule;
        if (HasSameGestureAndScope(cfg, r)) {
            if (!replaceConflicts) {
                ++outSkipped;
                continue;
            }
            cfg.rules.erase(
                std::remove_if(cfg.rules.begin(), cfg.rules.end(),
                               [&](const GestureRule& existing) { return SameGestureAndScope(existing, r); }),
                cfg.rules.end());
        }
        r.id = cfg.nextRuleId++;
        cfg.rules.push_back(std::move(r));
        ++added;
    }
    return added;
}

void PopulateFirstRunDefaultRules(AppConfig& cfg) {
    // 12 zero-conflict core defaults (Green 5 / Yellow 4 / Red 3).
    const wchar_t* defaultNames[] = {
        L"复制",
        L"粘贴",
        L"撤销",
        L"重做",
        L"手势说明悬浮窗",
        L"关闭标签页",
        L"恢复误关标签页",
        L"刷新页面",
        L"区域截图",
        L"关闭当前窗口",
        L"呼出/收起触摸键盘",
        L"呼出/收起虚拟触摸板",
    };

    const auto& catalog = GetCommonPresetCatalog();
    std::vector<size_t> indices;
    for (const wchar_t* name : defaultNames) {
        for (size_t i = 0; i < catalog.size(); ++i) {
            if (catalog[i].rule.name == name) {
                indices.push_back(i);
                break;
            }
        }
    }
    size_t skipped = 0;
    AddSelectedPresets(cfg, indices, skipped);
}

} // namespace touchkey
