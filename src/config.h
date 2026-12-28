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
    float triggerBarScale = 1.0f;         // [0.75, 1.40]
    int triggerBarIdleAlpha = 148;        // [60, 255]
    bool triggerBarAutoShowHint = false;
    bool allowElevatedRunCommand = false;
    int uiThemeMode = 0;                  // 0=system, 1=light, 2=dark
    float minScore = 0.72f;
    uint64_t nextRuleId = 1;
    std::vector<GestureRule> rules;
};

enum class ConfigLoadStatus {
    Ok = 0,
    NotFound,
    ReadError,
    ParseError
};

std::wstring GetExeDirectory();
std::wstring GetExeFullPath();
std::wstring GetConfigDirectory();
std::wstring GetConfigFilePath();
std::wstring GetLogFilePath();

std::string SerializeConfigJson(const AppConfig& config);
bool DeserializeConfigJson(const std::string& jsonText, AppConfig& outConfig, std::wstring& outError);

ConfigLoadStatus LoadConfigEx(AppConfig& outConfig, const std::wstring& path, std::wstring& outError);
bool LoadConfig(AppConfig& outConfig, const std::wstring& path = L"");
bool SaveConfig(const AppConfig& config, const std::wstring& path = L"");
std::wstring BackupCorruptConfigFile(const std::wstring& path);

void LogLine(const std::wstring& message);

} // namespace touchkey
