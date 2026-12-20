#pragma once

#include "gesture_recognizer.h"

#include <cstdint>
#include <string>
#include <vector>

namespace touchkey {

struct AppConfig {
    bool enabled = true;
    bool toastEnabled = true;
    bool triggerBarVisible = true;
    bool triggerBarCollapsed = false;
    float triggerBarXRatio = 0.02f;
    float triggerBarYRatio = 0.50f;
    float minScore = 0.72f;
    uint64_t nextRuleId = 1;
    std::vector<GestureRule> rules;
};

std::wstring GetExeDirectory();
std::wstring GetExeFullPath();
std::wstring GetConfigDirectory();
std::wstring GetConfigFilePath();
std::wstring GetLogFilePath();

std::string SerializeConfigJson(const AppConfig& config);
bool DeserializeConfigJson(const std::string& jsonText, AppConfig& outConfig, std::wstring& outError);

bool LoadConfig(AppConfig& outConfig, const std::wstring& path = L"");
bool SaveConfig(const AppConfig& config, const std::wstring& path = L"");

void LogLine(const std::wstring& message);

} // namespace touchkey
