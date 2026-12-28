#include "config.h"
#include "str_util.h"
#include "win_raii.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iomanip>
#include <limits>
#include <mutex>
#include <sstream>

namespace touchkey {

namespace {

std::mutex g_logMutex;
constexpr uint64_t kMaxLogBytes = 512 * 1024;
constexpr int kMaxJsonNestingDepth = 64;

float FiniteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

std::string EscapeJsonString(const std::wstring& ws) {
    const std::string utf8 = WideToUtf8(ws);
    std::string out;
    out.reserve(utf8.size() + 2);
    out.push_back('"');
    for (unsigned char c : utf8) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8] = {};
                snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned int>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

void AppendUtf8CodePoint(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : s_(text) {}

    void SkipWs() {
        while (pos_ < s_.size() && (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    bool AtEnd() {
        SkipWs();
        return pos_ >= s_.size();
    }

    bool Peek(char c) {
        SkipWs();
        return pos_ < s_.size() && s_[pos_] == c;
    }

    bool Expect(char c) {
        SkipWs();
        if (pos_ < s_.size() && s_[pos_] == c) {
            ++pos_;
            return true;
        }
        error_ = std::string("期望字符 '") + c + "'";
        return false;
    }

    bool EnterContainer() {
        if (depth_ >= kMaxJsonNestingDepth) {
            error_ = "JSON 嵌套过深";
            return false;
        }
        ++depth_;
        return true;
    }

    void LeaveContainer() {
        if (depth_ > 0) {
            --depth_;
        }
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            error_ = "期望字符串";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            const unsigned char uc = static_cast<unsigned char>(s_[pos_]);
            const char c = s_[pos_++];
            if (c == '"') {
                return true;
            }
            if (uc < 0x20) {
                error_ = "字符串包含未转义的控制字符";
                return false;
            }
            if (c == '\\') {
                if (pos_ >= s_.size()) {
                    error_ = "转义字符截断";
                    return false;
                }
                const char esc = s_[pos_++];
                switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t u1 = 0;
                    if (!ParseHex4(u1)) {
                        return false;
                    }
                    if (u1 >= 0xDC00 && u1 <= 0xDFFF) {
                        error_ = "孤立的 UTF-16 低代理项";
                        return false;
                    }
                    if (u1 >= 0xD800 && u1 <= 0xDBFF) {
                        if (pos_ + 2 <= s_.size() && s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                            pos_ += 2;
                            uint32_t u2 = 0;
                            if (!ParseHex4(u2)) {
                                return false;
                            }
                            if (u2 >= 0xDC00 && u2 <= 0xDFFF) {
                                const uint32_t cp = 0x10000 + (((u1 - 0xD800) << 10) | (u2 - 0xDC00));
                                AppendUtf8CodePoint(out, cp);
                                break;
                            }
                        }
                        error_ = "无效的 UTF-16 代理对";
                        return false;
                    }
                    AppendUtf8CodePoint(out, u1);
                    break;
                }
                default:
                    error_ = "未知转义字符";
                    return false;
                }
            } else {
                out.push_back(c);
            }
        }
        error_ = "字符串未闭合";
        return false;
    }

    bool ParseWideString(std::wstring& out) {
        std::string utf8;
        if (!ParseString(utf8)) {
            return false;
        }
        out = Utf8ToWide(utf8);
        return true;
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (s_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            out = true;
            return true;
        }
        if (s_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            out = false;
            return true;
        }
        error_ = "期望布尔值";
        return false;
    }

    bool ScanJsonNumber(size_t& outStart, size_t& outEnd, bool& outIsPureNonNegInt) {
        SkipWs();
        outStart = pos_;
        outIsPureNonNegInt = false;
        size_t i = pos_;
        if (i >= s_.size()) {
            error_ = "期望数字";
            return false;
        }
        bool hasSign = false;
        if (s_[i] == '-') {
            hasSign = true;
            ++i;
            if (i >= s_.size()) {
                error_ = "无效数字";
                return false;
            }
        }
        if (s_[i] == '0') {
            ++i;
            // Disallow leading zeros like 01 or 0x10.
            if (i < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[i])) || s_[i] == 'x' || s_[i] == 'X')) {
                error_ = "非法数字格式";
                return false;
            }
        } else if (std::isdigit(static_cast<unsigned char>(s_[i]))) {
            while (i < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i]))) {
                ++i;
            }
        } else {
            error_ = "期望合法 JSON 数字";
            return false;
        }

        bool hasFrac = false;
        if (i < s_.size() && s_[i] == '.') {
            hasFrac = true;
            ++i;
            if (i >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[i]))) {
                error_ = "数字小数部分缺失";
                return false;
            }
            while (i < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i]))) {
                ++i;
            }
        }

        bool hasExp = false;
        if (i < s_.size() && (s_[i] == 'e' || s_[i] == 'E')) {
            hasExp = true;
            ++i;
            if (i < s_.size() && (s_[i] == '+' || s_[i] == '-')) {
                ++i;
            }
            if (i >= s_.size() || !std::isdigit(static_cast<unsigned char>(s_[i]))) {
                error_ = "数字指数部分缺失";
                return false;
            }
            while (i < s_.size() && std::isdigit(static_cast<unsigned char>(s_[i]))) {
                ++i;
            }
        }

        outEnd = i;
        outIsPureNonNegInt = (!hasSign && !hasFrac && !hasExp);
        return true;
    }

    bool ParseNumber(double& out) {
        size_t start = 0;
        size_t end = 0;
        bool isInt = false;
        if (!ScanJsonNumber(start, end, isInt)) {
            return false;
        }
        const std::string token = s_.substr(start, end - start);
        errno = 0;
        char* parseEnd = nullptr;
        const double val = std::strtod(token.c_str(), &parseEnd);
        if (parseEnd != token.c_str() + token.size() || errno == ERANGE || !std::isfinite(val)) {
            error_ = "数字超出范围或非有限值";
            return false;
        }
        out = val;
        pos_ = end;
        return true;
    }

    bool ParseUint64(uint64_t& out) {
        size_t start = 0;
        size_t end = 0;
        bool isInt = false;
        if (!ScanJsonNumber(start, end, isInt)) {
            return false;
        }
        if (isInt) {
            uint64_t acc = 0;
            for (size_t i = start; i < end; ++i) {
                const uint64_t d = static_cast<uint64_t>(s_[i] - '0');
                if (acc > (std::numeric_limits<uint64_t>::max() - d) / 10ULL) {
                    error_ = "整数溢出";
                    return false;
                }
                acc = acc * 10ULL + d;
            }
            out = acc;
            pos_ = end;
            return true;
        }
        // Fallback for non-integer or negative numbers (clamped cleanly to 0 for legacy tolerance).
        const std::string token = s_.substr(start, end - start);
        errno = 0;
        char* parseEnd = nullptr;
        const double val = std::strtod(token.c_str(), &parseEnd);
        if (parseEnd != token.c_str() + token.size() || errno == ERANGE || !std::isfinite(val)) {
            error_ = "数字超出范围或非有限值";
            return false;
        }
        out = (val > 0.0) ? static_cast<uint64_t>(val) : 0ULL;
        pos_ = end;
        return true;
    }

    bool SkipValue() {
        SkipWs();
        if (pos_ >= s_.size()) {
            error_ = "JSON 意外结束";
            return false;
        }
        const char c = s_[pos_];
        if (c == '"') {
            std::string dummy;
            return ParseString(dummy);
        }
        if (c == '{') {
            if (!EnterContainer()) return false;
            ++pos_;
            if (Peek('}')) {
                ++pos_;
                LeaveContainer();
                return true;
            }
            while (true) {
                std::string k;
                if (!ParseString(k) || !Expect(':') || !SkipValue()) {
                    LeaveContainer();
                    return false;
                }
                if (Peek(',')) {
                    ++pos_;
                    continue;
                }
                const bool ok = Expect('}');
                LeaveContainer();
                return ok;
            }
        }
        if (c == '[') {
            if (!EnterContainer()) return false;
            ++pos_;
            if (Peek(']')) {
                ++pos_;
                LeaveContainer();
                return true;
            }
            while (true) {
                if (!SkipValue()) {
                    LeaveContainer();
                    return false;
                }
                if (Peek(',')) {
                    ++pos_;
                    continue;
                }
                const bool ok = Expect(']');
                LeaveContainer();
                return ok;
            }
        }
        if (c == 't') {
            bool b = false;
            return ParseBool(b);
        }
        if (c == 'f') {
            bool b = false;
            return ParseBool(b);
        }
        if (s_.compare(pos_, 4, "null") == 0) {
            pos_ += 4;
            return true;
        }
        double n = 0.0;
        return ParseNumber(n);
    }

    void SetError(const std::string& msg) { error_ = msg; }
    const std::string& Error() const { return error_; }

private:
    bool ParseHex4(uint32_t& out) {
        if (pos_ + 4 > s_.size()) {
            error_ = "Unicode 转义截断";
            return false;
        }
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char h = s_[pos_++];
            out <<= 4;
            if (h >= '0' && h <= '9') out |= static_cast<uint32_t>(h - '0');
            else if (h >= 'a' && h <= 'f') out |= static_cast<uint32_t>(10 + (h - 'a'));
            else if (h >= 'A' && h <= 'F') out |= static_cast<uint32_t>(10 + (h - 'A'));
            else {
                error_ = "无效十六进制字符";
                return false;
            }
        }
        return true;
    }

    const std::string& s_;
    size_t pos_ = 0;
    int depth_ = 0;
    std::string error_;
};

bool IsDirectoryWritable(const std::wstring& dir) {
    const std::wstring existingCfg = dir + L"\\touchkey.json";
    if (GetFileAttributesW(existingCfg.c_str()) != INVALID_FILE_ATTRIBUTES) {
        ScopedHandle h(CreateFileW(existingCfg.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES,
                                   FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                                   OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (h.Valid()) {
            return true;
        }
    }

    const std::wstring probe = dir + L"\\.touchkey_write_probe.tmp";
    ScopedHandle h(CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    return h.Valid();
}

bool ParsePointArray(JsonParser& p, std::vector<Point2D>& outPts) {
    outPts.clear();
    if (!p.EnterContainer()) {
        return false;
    }
    if (!p.Expect('[')) {
        p.LeaveContainer();
        return false;
    }
    if (p.Peek(']')) {
        const bool ok = p.Expect(']');
        p.LeaveContainer();
        return ok;
    }
    while (true) {
        if (!p.EnterContainer()) {
            p.LeaveContainer();
            return false;
        }
        if (!p.Expect('[')) {
            p.LeaveContainer();
            p.LeaveContainer();
            return false;
        }
        double x = 0.0;
        double y = 0.0;
        if (!p.ParseNumber(x) || !p.Expect(',') || !p.ParseNumber(y) || !p.Expect(']')) {
            p.LeaveContainer();
            p.LeaveContainer();
            return false;
        }
        p.LeaveContainer();
        outPts.push_back({static_cast<float>(x), static_cast<float>(y)});
        if (p.Peek(',')) {
            p.Expect(',');
            continue;
        }
        const bool ok = p.Expect(']');
        p.LeaveContainer();
        return ok;
    }
}

bool ParseHotkeyObject(JsonParser& p, HotkeySpec& outHk) {
    outHk = {};
    if (!p.EnterContainer()) {
        return false;
    }
    if (!p.Expect('{')) {
        p.LeaveContainer();
        return false;
    }
    if (p.Peek('}')) {
        const bool ok = p.Expect('}');
        p.LeaveContainer();
        return ok;
    }
    while (true) {
        std::string key;
        if (!p.ParseString(key) || !p.Expect(':')) {
            p.LeaveContainer();
            return false;
        }
        if (key == "ctrl") {
            if (!p.ParseBool(outHk.ctrl)) { p.LeaveContainer(); return false; }
        } else if (key == "alt") {
            if (!p.ParseBool(outHk.alt)) { p.LeaveContainer(); return false; }
        } else if (key == "shift") {
            if (!p.ParseBool(outHk.shift)) { p.LeaveContainer(); return false; }
        } else if (key == "win") {
            if (!p.ParseBool(outHk.win)) { p.LeaveContainer(); return false; }
        } else if (key == "vk") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            outHk.vk = static_cast<uint16_t>(std::clamp(static_cast<int>(std::llround(v)), 0, 255));
        } else {
            if (!p.SkipValue()) { p.LeaveContainer(); return false; }
        }

        if (p.Peek(',')) {
            p.Expect(',');
            continue;
        }
        const bool ok = p.Expect('}');
        p.LeaveContainer();
        return ok;
    }
}

bool ParseRuleObject(JsonParser& p, GestureRule& outRule, bool& outSkipLegacyRule) {
    outRule = {};
    outSkipLegacyRule = false;
    if (!p.EnterContainer()) {
        return false;
    }
    if (!p.Expect('{')) {
        p.LeaveContainer();
        return false;
    }
    if (p.Peek('}')) {
        const bool ok = p.Expect('}');
        p.LeaveContainer();
        return ok;
    }
    while (true) {
        std::string key;
        if (!p.ParseString(key) || !p.Expect(':')) {
            p.LeaveContainer();
            return false;
        }
        if (key == "id") {
            if (!p.ParseUint64(outRule.id)) { p.LeaveContainer(); return false; }
        } else if (key == "name") {
            if (!p.ParseWideString(outRule.name)) { p.LeaveContainer(); return false; }
        } else if (key == "enabled") {
            if (!p.ParseBool(outRule.enabled)) { p.LeaveContainer(); return false; }
        } else if (key == "fingerCount") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            outRule.fingerCount = std::clamp(static_cast<int>(std::llround(v)), 1, 4);
        } else if (key == "kind") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            const int rawKind = static_cast<int>(std::llround(v));
            if (rawKind == 3) {
                // Legacy EdgeNavigation rule removed in v1.1; skip silently on load.
                outSkipLegacyRule = true;
            } else if (rawKind == 4 || rawKind == 5) {
                outRule.kind = static_cast<GestureKind>(rawKind);
            } else {
                const int kv = std::clamp(rawKind, 0, 2);
                outRule.kind = static_cast<GestureKind>(kv);
            }
        } else if (key == "direction") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            const int dv = std::clamp(static_cast<int>(std::llround(v)), 0, kDirectionCount - 1);
            outRule.direction = static_cast<DirectionType>(dv);
        } else if (key == "builtinShape") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            const int sv = std::clamp(static_cast<int>(std::llround(v)), 0, kBuiltinShapeCount - 1);
            outRule.builtinShape = static_cast<BuiltinShapeType>(sv);
        } else if (key == "edgeGesture") {
            if (!p.SkipValue()) { p.LeaveContainer(); return false; }
        } else if (key == "triggerChannel") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            const int cv = std::clamp(static_cast<int>(std::llround(v)), 0, 3);
            outRule.triggerChannel = static_cast<TriggerChannel>(cv);
        } else if (key == "reverseShape") {
            if (!p.ParseBool(outRule.reverseShape)) { p.LeaveContainer(); return false; }
        } else if (key == "customPoints") {
            if (!ParsePointArray(p, outRule.customPoints)) { p.LeaveContainer(); return false; }
        } else if (key == "targetProcess") {
            if (!p.ParseWideString(outRule.targetProcess)) { p.LeaveContainer(); return false; }
        } else if (key == "actionType") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { p.LeaveContainer(); return false; }
            const int av = std::clamp(static_cast<int>(std::llround(v)), 0, kActionTypeCount - 1);
            outRule.actionType = static_cast<ActionType>(av);
        } else if (key == "hotkey") {
            if (!ParseHotkeyObject(p, outRule.hotkey)) { p.LeaveContainer(); return false; }
        } else if (key == "commandPath") {
            if (!p.ParseWideString(outRule.commandPath)) { p.LeaveContainer(); return false; }
        } else if (key == "commandArgs") {
            if (!p.ParseWideString(outRule.commandArgs)) { p.LeaveContainer(); return false; }
        } else {
            if (!p.SkipValue()) { p.LeaveContainer(); return false; }
        }

        if (p.Peek(',')) {
            p.Expect(',');
            continue;
        }
        const bool ok = p.Expect('}');
        p.LeaveContainer();
        return ok;
    }
}

} // namespace

std::wstring GetExeFullPath() {
    std::wstring buf(MAX_PATH, L'\0');
    while (true) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return {};
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return buf;
        }
        buf.resize(buf.size() * 2);
    }
}

std::wstring GetExeDirectory() {
    std::wstring full = GetExeFullPath();
    const size_t pos = full.find_last_of(L"\\/");
    if (pos == std::wstring::npos) {
        return L".";
    }
    return full.substr(0, pos);
}

std::wstring GetConfigDirectory() {
    static std::wstring cachedDir;
    if (!cachedDir.empty()) {
        return cachedDir;
    }

    const std::wstring exeDir = GetExeDirectory();
    if (IsDirectoryWritable(exeDir)) {
        cachedDir = exeDir;
        return cachedDir;
    }

    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        std::wstring dir = std::wstring(appData) + L"\\TouchKey";
        CoTaskMemFree(appData);
        CreateDirectoryW(dir.c_str(), nullptr);
        cachedDir = dir;
        return cachedDir;
    }
    cachedDir = exeDir;
    return cachedDir;
}

std::wstring GetConfigFilePath() {
    return GetConfigDirectory() + L"\\touchkey.json";
}

std::wstring GetLogFilePath() {
    return GetConfigDirectory() + L"\\touchkey.log";
}

std::string SerializeConfigJson(const AppConfig& config) {
    const float safeX = std::clamp(FiniteOr(config.triggerBarXRatio, 0.02f), 0.0f, 1.0f);
    const float safeY = std::clamp(FiniteOr(config.triggerBarYRatio, 0.50f), 0.08f, 0.92f);
    const float safeScale = std::clamp(FiniteOr(config.triggerBarScale, 1.0f), 0.75f, 1.40f);
    const int safeAlpha = std::clamp(config.triggerBarIdleAlpha, 60, 255);
    const int safeTheme = std::clamp(config.uiThemeMode, 0, 2);
    const float safeMinScore = std::clamp(FiniteOr(config.minScore, 0.72f), 0.50f, 0.95f);

    std::ostringstream oss;
    oss << std::setprecision(6);
    oss << "{\n";
    oss << "  \"enabled\": " << (config.enabled ? "true" : "false") << ",\n";
    oss << "  \"toastEnabled\": " << (config.toastEnabled ? "true" : "false") << ",\n";
    oss << "  \"triggerBarVisible\": " << (config.triggerBarVisible ? "true" : "false") << ",\n";
    oss << "  \"triggerBarCollapsed\": " << (config.triggerBarCollapsed ? "true" : "false") << ",\n";
    oss << "  \"triggerBarXRatio\": " << safeX << ",\n";
    oss << "  \"triggerBarYRatio\": " << safeY << ",\n";
    oss << "  \"triggerBarScale\": " << safeScale << ",\n";
    oss << "  \"triggerBarIdleAlpha\": " << safeAlpha << ",\n";
    oss << "  \"triggerBarAutoShowHint\": " << (config.triggerBarAutoShowHint ? "true" : "false") << ",\n";
    oss << "  \"allowElevatedRunCommand\": " << (config.allowElevatedRunCommand ? "true" : "false") << ",\n";
    oss << "  \"uiThemeMode\": " << safeTheme << ",\n";
    oss << "  \"minScore\": " << safeMinScore << ",\n";
    oss << "  \"nextRuleId\": " << config.nextRuleId << ",\n";
    oss << "  \"rules\": [";
    if (!config.rules.empty()) {
        oss << "\n";
    }
    for (size_t i = 0; i < config.rules.size(); ++i) {
        const auto& r = config.rules[i];
        oss << "    {\n";
        oss << "      \"id\": " << r.id << ",\n";
        oss << "      \"name\": " << EscapeJsonString(r.name) << ",\n";
        oss << "      \"enabled\": " << (r.enabled ? "true" : "false") << ",\n";
        oss << "      \"fingerCount\": " << r.fingerCount << ",\n";
        oss << "      \"kind\": " << static_cast<int>(r.kind) << ",\n";
        oss << "      \"direction\": " << static_cast<int>(r.direction) << ",\n";
        oss << "      \"builtinShape\": " << static_cast<int>(r.builtinShape) << ",\n";
        oss << "      \"triggerChannel\": " << static_cast<int>(r.triggerChannel) << ",\n";
        oss << "      \"reverseShape\": " << (r.reverseShape ? "true" : "false") << ",\n";
        oss << "      \"customPoints\": [";
        for (size_t j = 0; j < r.customPoints.size(); ++j) {
            if (j > 0) oss << ",";
            oss << "[" << FiniteOr(r.customPoints[j].x, 0.0f) << ","
                << FiniteOr(r.customPoints[j].y, 0.0f) << "]";
        }
        oss << "],\n";
        oss << "      \"targetProcess\": " << EscapeJsonString(r.targetProcess) << ",\n";
        oss << "      \"actionType\": " << static_cast<int>(r.actionType) << ",\n";
        oss << "      \"hotkey\": { \"ctrl\": " << (r.hotkey.ctrl ? "true" : "false")
            << ", \"alt\": " << (r.hotkey.alt ? "true" : "false")
            << ", \"shift\": " << (r.hotkey.shift ? "true" : "false")
            << ", \"win\": " << (r.hotkey.win ? "true" : "false")
            << ", \"vk\": " << r.hotkey.vk << " },\n";
        oss << "      \"commandPath\": " << EscapeJsonString(r.commandPath) << ",\n";
        oss << "      \"commandArgs\": " << EscapeJsonString(r.commandArgs) << "\n";
        oss << "    }";
        if (i + 1 < config.rules.size()) {
            oss << ",";
        }
        oss << "\n";
    }
    if (!config.rules.empty()) {
        oss << "  ";
    }
    oss << "]\n";
    oss << "}\n";
    return oss.str();
}

bool DeserializeConfigJson(const std::string& jsonText, AppConfig& outConfig, std::wstring& outError) {
    outConfig = {};
    JsonParser p(jsonText);
    if (!p.EnterContainer() || !p.Expect('{')) {
        outError = Utf8ToWide(p.Error());
        return false;
    }
    if (p.Peek('}')) {
        p.Expect('}');
        p.LeaveContainer();
        if (!p.AtEnd()) {
            outError = L"JSON 根对象后存在多余内容";
            return false;
        }
        return true;
    }
    bool sawXRatio = false;
    bool legacyDockRight = false;
    while (true) {
        std::string key;
        if (!p.ParseString(key) || !p.Expect(':')) {
            outError = Utf8ToWide(p.Error());
            return false;
        }
        if (key == "enabled") {
            if (!p.ParseBool(outConfig.enabled)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "toastEnabled") {
            if (!p.ParseBool(outConfig.toastEnabled)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "triggerBarVisible") {
            if (!p.ParseBool(outConfig.triggerBarVisible)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "triggerBarCollapsed") {
            if (!p.ParseBool(outConfig.triggerBarCollapsed)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "triggerBarXRatio") {
            double v = 0.02;
            if (!p.ParseNumber(v)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.triggerBarXRatio = std::clamp(static_cast<float>(v), 0.0f, 1.0f);
            sawXRatio = true;
        } else if (key == "triggerBarDockRight") {
            if (!p.ParseBool(legacyDockRight)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "triggerBarYRatio") {
            double v = 0.5;
            if (!p.ParseNumber(v)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.triggerBarYRatio = std::clamp(static_cast<float>(v), 0.08f, 0.92f);
        } else if (key == "triggerBarScale") {
            double v = 1.0;
            if (!p.ParseNumber(v)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.triggerBarScale = std::clamp(static_cast<float>(v), 0.75f, 1.40f);
        } else if (key == "triggerBarIdleAlpha") {
            double v = 148.0;
            if (!p.ParseNumber(v)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.triggerBarIdleAlpha = std::clamp(static_cast<int>(std::llround(v)), 60, 255);
        } else if (key == "triggerBarAutoShowHint") {
            if (!p.ParseBool(outConfig.triggerBarAutoShowHint)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "allowElevatedRunCommand") {
            if (!p.ParseBool(outConfig.allowElevatedRunCommand)) { outError = Utf8ToWide(p.Error()); return false; }
        } else if (key == "uiThemeMode") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.uiThemeMode = std::clamp(static_cast<int>(std::llround(v)), 0, 2);
        } else if (key == "minScore") {
            double v = 0.0;
            if (!p.ParseNumber(v)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.minScore = std::clamp(static_cast<float>(v), 0.50f, 0.95f);
        } else if (key == "nextRuleId") {
            uint64_t nid = 1;
            if (!p.ParseUint64(nid)) { outError = Utf8ToWide(p.Error()); return false; }
            outConfig.nextRuleId = (nid >= 1) ? nid : 1;
        } else if (key == "rules") {
            if (!p.EnterContainer() || !p.Expect('[')) {
                outError = Utf8ToWide(p.Error());
                return false;
            }
            if (!p.Peek(']')) {
                while (true) {
                    GestureRule r;
                    bool skipLegacy = false;
                    if (!ParseRuleObject(p, r, skipLegacy)) {
                        outError = Utf8ToWide(p.Error());
                        return false;
                    }
                    if (!skipLegacy) {
                        outConfig.rules.push_back(std::move(r));
                    }
                    if (p.Peek(',')) {
                        p.Expect(',');
                        continue;
                    }
                    break;
                }
            }
            if (!p.Expect(']')) {
                outError = Utf8ToWide(p.Error());
                return false;
            }
            p.LeaveContainer();
        } else {
            if (!p.SkipValue()) {
                outError = Utf8ToWide(p.Error());
                return false;
            }
        }

        if (p.Peek(',')) {
            p.Expect(',');
            continue;
        }
        if (!p.Expect('}')) {
            outError = Utf8ToWide(p.Error());
            return false;
        }
        p.LeaveContainer();
        break;
    }

    if (!p.AtEnd()) {
        outError = L"JSON 根对象后存在多余内容";
        return false;
    }

    if (!sawXRatio && legacyDockRight) {
        outConfig.triggerBarXRatio = 0.98f;
    }

    uint64_t maxId = 0;
    for (auto& r : outConfig.rules) {
        if (r.id > maxId) maxId = r.id;
    }
    if (outConfig.nextRuleId <= maxId) {
        outConfig.nextRuleId = maxId + 1;
    }
    return true;
}

ConfigLoadStatus LoadConfigEx(AppConfig& outConfig, const std::wstring& path, std::wstring& outError) {
    outConfig = {};
    outError.clear();
    const std::wstring targetPath = path.empty() ? GetConfigFilePath() : path;
    ScopedHandle h(CreateFileW(targetPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h.Valid()) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) {
            return ConfigLoadStatus::NotFound;
        }
        outError = L"打开配置文件失败，错误码: " + std::to_wstring(err);
        return ConfigLoadStatus::ReadError;
    }

    LARGE_INTEGER fileSize = {};
    if (!GetFileSizeEx(h.Get(), &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 8 * 1024 * 1024) {
        outError = L"配置文件为空或超过 8MB 限制";
        return ConfigLoadStatus::ReadError;
    }

    std::string content(static_cast<size_t>(fileSize.QuadPart), '\0');
    DWORD readBytes = 0;
    const BOOL ok = ReadFile(h.Get(), content.data(), static_cast<DWORD>(content.size()), &readBytes, nullptr);
    if (!ok || readBytes != content.size()) {
        outError = L"读取配置文件失败，错误码: " + std::to_wstring(GetLastError());
        return ConfigLoadStatus::ReadError;
    }

    // Strip UTF-8 BOM if present.
    if (content.size() >= 3 &&
        static_cast<unsigned char>(content[0]) == 0xEF &&
        static_cast<unsigned char>(content[1]) == 0xBB &&
        static_cast<unsigned char>(content[2]) == 0xBF) {
        content.erase(0, 3);
    }

    if (!DeserializeConfigJson(content, outConfig, outError)) {
        LogLine(L"配置解析失败: " + outError);
        outConfig = {};
        return ConfigLoadStatus::ParseError;
    }
    return ConfigLoadStatus::Ok;
}

bool LoadConfig(AppConfig& outConfig, const std::wstring& path) {
    std::wstring err;
    return LoadConfigEx(outConfig, path, err) == ConfigLoadStatus::Ok;
}

std::wstring BackupCorruptConfigFile(const std::wstring& path) {
    const std::wstring targetPath = path.empty() ? GetConfigFilePath() : path;
    SYSTEMTIME st = {};
    GetLocalTime(&st);
    wchar_t ts[32] = {};
    swprintf_s(ts, L"%04u%02u%02u-%02u%02u%02u",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    const std::wstring backupPath = targetPath + L".corrupt." + ts + L".bak";
    if (CopyFileW(targetPath.c_str(), backupPath.c_str(), FALSE)) {
        LogLine(L"已备份损坏的配置文件到: " + backupPath);
        return backupPath;
    }
    LogLine(L"备份损坏的配置文件失败，错误码: " + std::to_wstring(GetLastError()));
    return {};
}

bool SaveConfig(const AppConfig& config, const std::wstring& path) {
    const std::wstring targetPath = path.empty() ? GetConfigFilePath() : path;
    const std::wstring tmpPath = targetPath + L".tmp";
    const std::string json = SerializeConfigJson(config);

    {
        ScopedHandle h(CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                   CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (!h.Valid()) {
            LogLine(L"配置写入临时文件失败，错误码: " + std::to_wstring(GetLastError()));
            return false;
        }

        DWORD written = 0;
        const BOOL ok = WriteFile(h.Get(), json.data(), static_cast<DWORD>(json.size()), &written, nullptr);
        FlushFileBuffers(h.Get());
        if (!ok || written != json.size()) {
            h.Reset();
            DeleteFileW(tmpPath.c_str());
            return false;
        }
    }

    if (!MoveFileExW(tmpPath.c_str(), targetPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        LogLine(L"配置原子替换失败，错误码: " + std::to_wstring(GetLastError()));
        return false;
    }
    return true;
}

void LogLine(const std::wstring& message) {
    std::lock_guard<std::mutex> lock(g_logMutex);
    const std::wstring logPath = GetLogFilePath();

    // Rotate if log exceeds 512 KB.
    WIN32_FILE_ATTRIBUTE_DATA attrs = {};
    if (GetFileAttributesExW(logPath.c_str(), GetFileExInfoStandard, &attrs)) {
        const uint64_t size = (static_cast<uint64_t>(attrs.nFileSizeHigh) << 32) | attrs.nFileSizeLow;
        if (size > kMaxLogBytes) {
            const std::wstring bakPath = logPath + L".old";
            MoveFileExW(logPath.c_str(), bakPath.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    SYSTEMTIME st = {};
    GetLocalTime(&st);
    wchar_t ts[64] = {};
    swprintf_s(ts, L"[%04u-%02u-%02u %02u:%02u:%02u.%03u] ",
               st.wYear, st.wMonth, st.wDay,
               st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    const std::string line = WideToUtf8(std::wstring(ts) + message + L"\r\n");

    ScopedHandle h(CreateFileW(logPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (h.Valid()) {
        DWORD written = 0;
        WriteFile(h.Get(), line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
    }
}

} // namespace touchkey
