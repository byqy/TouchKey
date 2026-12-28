#pragma once

#include "config.h"

#include <cstddef>
#include <vector>

namespace touchkey {

struct QuickHotkeyPreset {
    const wchar_t* label;
    HotkeySpec hotkey;
};

struct PresetRuleTemplate {
    const wchar_t* category;
    bool defaultChecked;
    GestureRule rule;
};

const std::vector<QuickHotkeyPreset>& GetQuickHotkeyPresets();
const std::vector<PresetRuleTemplate>& GetCommonPresetCatalog();

bool HasSameGestureAndScope(const AppConfig& cfg, const GestureRule& candidate);
int FindConflictingRuleIndex(const AppConfig& cfg, const GestureRule& candidate, int excludeIndex = -1);
size_t InsertRuleAfterSameChannel(std::vector<GestureRule>& rules, GestureRule rule);
bool MoveRuleInConfig(std::vector<GestureRule>& rules,
                      const std::vector<size_t>& displayedIndices,
                      int fromVisibleRow,
                      int dropBeforeVisibleRow);
size_t AddSelectedPresets(AppConfig& cfg,
                          const std::vector<size_t>& indices,
                          size_t& outSkipped,
                          bool replaceConflicts = false);
void PopulateFirstRunDefaultRules(AppConfig& cfg);

} // namespace touchkey
