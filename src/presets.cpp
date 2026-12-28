#include "presets.h"
#include "str_util.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <string>

namespace touchkey {

namespace {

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
                               HotkeySpec hk = {},
                               int fingerCount = 1) {
    GestureRule r;
    r.name = name;
    r.enabled = true;
    r.fingerCount = fingerCount;
    r.triggerChannel = ch;
    r.kind = GestureKind::Direction;
    r.direction = dir;
    r.actionType = act;
    r.hotkey = hk;
    return r;
}

GestureRule MakeChannelTapRule(const wchar_t* name,
                               TriggerChannel ch,
                               int fingerCount,
                               bool doubleTap,
                               ActionType act) {
    GestureRule r;
    r.name = name;
    r.enabled = true;
    r.fingerCount = fingerCount;
    r.triggerChannel = ch;
    r.kind = doubleTap ? GestureKind::DoubleTap : GestureKind::Tap;
    r.actionType = act;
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
        {L"前进 (浏览器前进)", {false, false, false, false, VK_BROWSER_FORWARD}},
        {L"退格 / 删除 (Backspace)", {false, false, false, false, VK_BACK}},
        {L"向后删除 (Delete)", {false, false, false, false, VK_DELETE}},
        {L"回车 / 确认 (Enter)", {false, false, false, false, VK_RETURN}},
        {L"取消 / 退出 (Esc)", {false, false, false, false, VK_ESCAPE}},
        {L"新建标签页 (Ctrl + T)", {true, false, false, false, 'T'}},
        {L"下一个标签页 (Ctrl + Tab)", {true, false, false, false, VK_TAB}},
        {L"上一个标签页 (Ctrl + Shift + Tab)", {true, false, true, false, VK_TAB}},
        {L"上一应用 (Alt + Shift + Tab)", {false, true, true, false, VK_TAB}},
        {L"播放/暂停", {false, false, false, false, VK_MEDIA_PLAY_PAUSE}},
        {L"方向键 上 (↑)", {false, false, false, false, VK_UP}},
        {L"方向键 下 (↓)", {false, false, false, false, VK_DOWN}},
        {L"方向键 左 (←)", {false, false, false, false, VK_LEFT}},
        {L"方向键 右 (→)", {false, false, false, false, VK_RIGHT}},
        {L"选区 上 (Shift + ↑)", {false, false, true, false, VK_UP}},
        {L"选区 下 (Shift + ↓)", {false, false, true, false, VK_DOWN}},
        {L"选区 左 (Shift + ←)", {false, false, true, false, VK_LEFT}},
        {L"选区 右 (Shift + →)", {false, false, true, false, VK_RIGHT}},
        {L"仅 Ctrl", {true, false, false, false, 0}},
        {L"仅 Alt", {false, true, false, false, 0}},
        {L"仅 Shift", {false, false, true, false, 0}},
        {L"仅 Win (开始菜单)", {false, false, false, true, 0}},
        {L"切换输入法 (Ctrl + Shift)", {true, false, true, false, 0}},
        {L"切换输入法 (Alt + Shift)", {false, true, true, false, 0}},
    };
    return kPresets;
}

const std::vector<PresetRuleTemplate>& GetCommonPresetCatalog() {
    static const std::vector<PresetRuleTemplate> kCatalog = {
        // 绿键 · 编辑导航与选区 (17 rules, defaultChecked=true)
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"复制", TriggerChannel::Green, BuiltinShapeType::ShapeC, false, {true, false, false, false, 'C'})},
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"粘贴", TriggerChannel::Green, BuiltinShapeType::ShapeV, false, {true, false, false, false, 'V'})},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"撤销", TriggerChannel::Green, DirectionType::DownLeft, ActionType::Hotkey, {true, false, false, false, 'Z'}, 1)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"重做", TriggerChannel::Green, DirectionType::UpRight, ActionType::Hotkey, {true, false, false, false, 'Y'}, 1)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"全选", TriggerChannel::Green, BuiltinShapeType::Caret, false, {true, false, false, false, 'A'})},
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"保存", TriggerChannel::Green, BuiltinShapeType::ShapeS, false, {true, false, false, false, 'S'})},
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"后退", TriggerChannel::Green, BuiltinShapeType::ChevronLeft, false, {false, false, false, false, VK_BROWSER_BACK})},
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"前进", TriggerChannel::Green, BuiltinShapeType::ChevronRight, false, {false, false, false, false, VK_BROWSER_FORWARD})},
        {L"绿键 · 编辑导航与选区", true, MakeChannelShapeRule(L"手势说明悬浮窗", TriggerChannel::Green, BuiltinShapeType::ShapeO, false, {}, ActionType::ToggleCheatSheet)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"方向键 上", TriggerChannel::Green, DirectionType::Up, ActionType::Hotkey, {false, false, false, false, VK_UP}, 1)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"方向键 下", TriggerChannel::Green, DirectionType::Down, ActionType::Hotkey, {false, false, false, false, VK_DOWN}, 1)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"方向键 左", TriggerChannel::Green, DirectionType::Left, ActionType::Hotkey, {false, false, false, false, VK_LEFT}, 1)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"方向键 右", TriggerChannel::Green, DirectionType::Right, ActionType::Hotkey, {false, false, false, false, VK_RIGHT}, 1)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"选区 上 (Shift+↑)", TriggerChannel::Green, DirectionType::Up, ActionType::Hotkey, {false, false, true, false, VK_UP}, 2)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"选区 下 (Shift+↓)", TriggerChannel::Green, DirectionType::Down, ActionType::Hotkey, {false, false, true, false, VK_DOWN}, 2)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"选区 左 (Shift+←)", TriggerChannel::Green, DirectionType::Left, ActionType::Hotkey, {false, false, true, false, VK_LEFT}, 2)},
        {L"绿键 · 编辑导航与选区", true, MakeChannelDirRule(L"选区 右 (Shift+→)", TriggerChannel::Green, DirectionType::Right, ActionType::Hotkey, {false, false, true, false, VK_RIGHT}, 2)},

        // 黄键 · 标签浏览与编辑控制 (12 rules, defaultChecked=true)
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"关闭标签页", TriggerChannel::Yellow, BuiltinShapeType::ShapeW, false, {true, false, false, false, 'W'})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"恢复误关标签页", TriggerChannel::Yellow, BuiltinShapeType::ShapeW, true, {true, false, true, false, 'T'})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"新建标签页", TriggerChannel::Yellow, BuiltinShapeType::Caret, false, {true, false, false, false, 'T'})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"上一个标签页", TriggerChannel::Yellow, BuiltinShapeType::ChevronLeft, false, {true, false, true, false, VK_TAB})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"下一个标签页", TriggerChannel::Yellow, BuiltinShapeType::ChevronRight, false, {true, false, false, false, VK_TAB})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"刷新页面", TriggerChannel::Yellow, BuiltinShapeType::ShapeO, false, {false, false, false, false, VK_F5})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"区域截图", TriggerChannel::Yellow, BuiltinShapeType::ShapeS, false, {false, false, true, true, 'S'})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelShapeRule(L"剪切", TriggerChannel::Yellow, BuiltinShapeType::ShapeC, false, {true, false, false, false, 'X'})},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelDirRule(L"退格删除", TriggerChannel::Yellow, DirectionType::Left, ActionType::Hotkey, {false, false, false, false, VK_BACK}, 2)},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelDirRule(L"向后删除", TriggerChannel::Yellow, DirectionType::Right, ActionType::Hotkey, {false, false, false, false, VK_DELETE}, 2)},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelDirRule(L"回车确认", TriggerChannel::Yellow, DirectionType::Up, ActionType::Hotkey, {false, false, false, false, VK_RETURN}, 2)},
        {L"黄键 · 标签浏览与编辑控制", true, MakeChannelDirRule(L"取消 / 退出", TriggerChannel::Yellow, DirectionType::Down, ActionType::Hotkey, {false, false, false, false, VK_ESCAPE}, 2)},

        // 红键 · 窗口与系统控制 (10 rules, defaultChecked=true)
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"呼出/收起触摸键盘", TriggerChannel::Red, DirectionType::Up, ActionType::ToggleTouchKeyboard, {}, 1)},
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"呼出/收起虚拟触摸板", TriggerChannel::Red, DirectionType::Down, ActionType::ToggleVirtualTouchpad, {}, 1)},
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"显示桌面", TriggerChannel::Red, DirectionType::Left, ActionType::Hotkey, {false, false, false, true, 'D'}, 1)},
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"任务视图", TriggerChannel::Red, DirectionType::Right, ActionType::Hotkey, {false, false, false, true, VK_TAB}, 1)},
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"上一应用", TriggerChannel::Red, BuiltinShapeType::ChevronLeft, false, {false, true, true, false, VK_TAB})},
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"下一应用", TriggerChannel::Red, BuiltinShapeType::ChevronRight, false, {false, true, false, false, VK_TAB})},
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"最大化/还原窗口", TriggerChannel::Red, BuiltinShapeType::Caret, false, {}, ActionType::ToggleMaximize)},
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"最小化窗口", TriggerChannel::Red, BuiltinShapeType::ShapeM, false, {}, ActionType::MinimizeWindow)},
        {L"红键 · 窗口与系统控制", true, MakeChannelShapeRule(L"关闭当前窗口", TriggerChannel::Red, BuiltinShapeType::ShapeW, false, {false, true, false, false, VK_F4})},
        {L"红键 · 窗口与系统控制", true, MakeChannelDirRule(L"锁定屏幕", TriggerChannel::Red, DirectionType::Down, ActionType::Hotkey, {false, false, false, true, 'L'}, 2)},

        // 鼠标 · 点击与自然滚动 (7 rules, defaultChecked=false, zero conflict with all 39 rules above)
        {L"鼠标 · 点击与自然滚动", false, MakeChannelTapRule(L"左键单击", TriggerChannel::Yellow, 1, false, ActionType::MouseLeftClick)},
        {L"鼠标 · 点击与自然滚动", false, MakeChannelTapRule(L"左键双击", TriggerChannel::Yellow, 1, true, ActionType::MouseLeftDoubleClick)},
        {L"鼠标 · 点击与自然滚动", false, MakeChannelTapRule(L"右键单击", TriggerChannel::Yellow, 2, false, ActionType::MouseRightClick)},
        {L"鼠标 · 点击与自然滚动", false, MakeChannelDirRule(L"向下滚动", TriggerChannel::Yellow, DirectionType::Up, ActionType::MouseScrollDown, {}, 1)},
        {L"鼠标 · 点击与自然滚动", false, MakeChannelDirRule(L"向上滚动", TriggerChannel::Yellow, DirectionType::Down, ActionType::MouseScrollUp, {}, 1)},
        {L"鼠标 · 点击与自然滚动", false, MakeChannelDirRule(L"向右滚动", TriggerChannel::Yellow, DirectionType::Left, ActionType::MouseScrollRight, {}, 1)},
        {L"鼠标 · 点击与自然滚动", false, MakeChannelDirRule(L"向左滚动", TriggerChannel::Yellow, DirectionType::Right, ActionType::MouseScrollLeft, {}, 1)},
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
    if (a.fingerCount != b.fingerCount) {
        return false;
    }
    if (a.kind == GestureKind::Direction) {
        return a.direction == b.direction;
    }
    if (a.kind == GestureKind::BuiltinShape) {
        return a.builtinShape == b.builtinShape && a.reverseShape == b.reverseShape;
    }
    if (a.kind == GestureKind::Tap || a.kind == GestureKind::DoubleTap) {
        return true;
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

int FindConflictingRuleIndex(const AppConfig& cfg, const GestureRule& candidate, int excludeIndex) {
    for (size_t i = 0; i < cfg.rules.size(); ++i) {
        if (excludeIndex >= 0 && static_cast<int>(i) == excludeIndex) {
            continue;
        }
        const auto& r = cfg.rules[i];
        if (!r.enabled) {
            continue;
        }
        if (SameGestureAndScope(r, candidate)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

size_t InsertRuleAfterSameChannel(std::vector<GestureRule>& rules, GestureRule rule) {
    size_t insertPos = rules.size();
    for (size_t i = rules.size(); i > 0; --i) {
        if (rules[i - 1].triggerChannel == rule.triggerChannel) {
            insertPos = i;
            break;
        }
    }
    rules.insert(rules.begin() + static_cast<ptrdiff_t>(insertPos), std::move(rule));
    return insertPos;
}

bool MoveRuleInConfig(std::vector<GestureRule>& rules,
                      const std::vector<size_t>& displayedIndices,
                      int fromVisibleRow,
                      int dropBeforeVisibleRow) {
    const int visCount = static_cast<int>(displayedIndices.size());
    if (visCount < 2 || fromVisibleRow < 0 || fromVisibleRow >= visCount ||
        dropBeforeVisibleRow < 0 || dropBeforeVisibleRow > visCount) {
        return false;
    }
    if (dropBeforeVisibleRow == fromVisibleRow || dropBeforeVisibleRow == fromVisibleRow + 1) {
        return false;
    }
    const size_t srcIdx = displayedIndices[static_cast<size_t>(fromVisibleRow)];
    if (srcIdx >= rules.size()) {
        return false;
    }

    size_t insertPos = 0;
    if (dropBeforeVisibleRow < visCount) {
        size_t targetIdx = displayedIndices[static_cast<size_t>(dropBeforeVisibleRow)];
        if (targetIdx >= rules.size()) {
            return false;
        }
        if (srcIdx < targetIdx) {
            --targetIdx;
        }
        insertPos = targetIdx;
    } else {
        const size_t lastIdx = displayedIndices.back();
        if (lastIdx >= rules.size()) {
            return false;
        }
        // Moving forward past last visible item: erasing srcIdx shifts lastIdx to lastIdx - 1,
        // so inserting at lastIdx places the item immediately after it.
        insertPos = (srcIdx < lastIdx) ? lastIdx : (lastIdx + 1);
    }

    GestureRule moved = std::move(rules[srcIdx]);
    rules.erase(rules.begin() + static_cast<ptrdiff_t>(srcIdx));
    insertPos = std::min(insertPos, rules.size());
    rules.insert(rules.begin() + static_cast<ptrdiff_t>(insertPos), std::move(moved));
    return true;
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
        InsertRuleAfterSameChannel(cfg.rules, std::move(r));
        ++added;
    }
    return added;
}

void PopulateFirstRunDefaultRules(AppConfig& cfg) {
    // 18 zero-conflict core defaults (Green 7 / Yellow 5 / Red 6).
    const wchar_t* defaultNames[] = {
        L"复制",
        L"粘贴",
        L"撤销",
        L"重做",
        L"后退",
        L"前进",
        L"手势说明悬浮窗",
        L"关闭标签页",
        L"恢复误关标签页",
        L"上一个标签页",
        L"下一个标签页",
        L"刷新页面",
        L"呼出/收起触摸键盘",
        L"呼出/收起虚拟触摸板",
        L"显示桌面",
        L"任务视图",
        L"下一应用",
        L"关闭当前窗口",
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
