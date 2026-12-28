#include "../src/action_executor.h"
#include "../src/autostart.h"
#include "../src/cheatsheet_overlay.h"
#include "../src/config.h"
#include "../src/gesture_recognizer.h"
#include "../src/hid_touch.h"
#include "../src/presets.h"

#include <cmath>
#include <iostream>
#include <string>
#include <vector>

using namespace touchkey;

namespace {

int g_passed = 0;
int g_failed = 0;

void Check(bool cond, const char* name, const std::string& detail = {}) {
    if (cond) {
        ++g_passed;
        std::cout << "[PASS] " << name << "\n";
    } else {
        ++g_failed;
        std::cout << "[FAIL] " << name;
        if (!detail.empty()) {
            std::cout << " -> " << detail;
        }
        std::cout << "\n";
    }
}

std::vector<Point2D> TransformStroke(const std::vector<Point2D>& src,
                                     float scale,
                                     float angleDeg,
                                     float offsetX,
                                     float offsetY,
                                     float jitterAmp = 0.0f) {
    const float rad = angleDeg * 3.14159265358979323846f / 180.0f;
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    std::vector<Point2D> out;
    out.reserve(src.size());
    for (size_t i = 0; i < src.size(); ++i) {
        const float px = (src[i].x - 0.5f) * scale;
        const float py = (src[i].y - 0.5f) * scale;
        const float jx = jitterAmp * std::sin(static_cast<float>(i) * 1.7f);
        const float jy = jitterAmp * std::cos(static_cast<float>(i) * 2.3f);
        out.push_back({
            offsetX + px * c - py * s + jx,
            offsetY + px * s + py * c + jy
        });
    }
    return out;
}

std::vector<Point2D> MakeLine(float x0, float y0, float x1, float y1, int steps = 20) {
    std::vector<Point2D> pts;
    pts.reserve(static_cast<size_t>(steps + 1));
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        pts.push_back({x0 + (x1 - x0) * t, y0 + (y1 - y0) * t});
    }
    return pts;
}

void TestBuiltinShapesWithJitterAndTilt() {
    const BuiltinShapeType shapes[kBuiltinShapeCount] = {
        BuiltinShapeType::ShapeS,
        BuiltinShapeType::ShapeZ,
        BuiltinShapeType::ShapeL,
        BuiltinShapeType::ShapeO,
        BuiltinShapeType::ShapeV,
        BuiltinShapeType::ShapeC,
        BuiltinShapeType::ShapeW,
        BuiltinShapeType::ChevronRight,
        BuiltinShapeType::ChevronLeft,
        BuiltinShapeType::Caret,
        BuiltinShapeType::ShapeM
    };
    const char* names[kBuiltinShapeCount] = {
        "ShapeS", "ShapeZ", "ShapeL", "ShapeO", "ShapeV", "ShapeC", "ShapeW",
        "ChevronRight", "ChevronLeft", "Caret", "ShapeM"
    };

    bool crossConfusionOk = true;
    std::string worstDetail;
    for (int i = 0; i < kBuiltinShapeCount; ++i) {
        GestureRule r;
        r.id = static_cast<uint64_t>(i + 1);
        r.name = L"Shape";
        r.enabled = true;
        r.fingerCount = 2;
        r.kind = GestureKind::BuiltinShape;
        r.builtinShape = shapes[i];

        const auto raw = GetBuiltinShapeRaw(shapes[i]);
        const auto drawn = TransformStroke(raw, 0.35f, (i % 2 == 0) ? 14.0f : -14.0f, 0.8f, 0.5f, 0.004f);
        const auto res = EvaluateGesture(2, drawn, L"notepad.exe", {r}, 0.78f);
        Check(res.matched && res.ruleIndex == 0 && res.score >= 0.85f, names[i],
              "score=" + std::to_string(res.score));

        const auto candNorm = NormalizeTemplate(drawn);
        const float candAspect = ComputeAspectRatio(drawn);
        for (int j = 0; j < kBuiltinShapeCount; ++j) {
            if (i == j) continue;
            float offScore = 0.0f;
            for (const auto& tpl : GetBuiltinShapeVariants(shapes[j])) {
                const float vScore = MatchShapeScore(candNorm, tpl, true, candAspect);
                if (vScore > offScore) {
                    offScore = vScore;
                }
            }
            if (offScore >= 0.75f) {
                crossConfusionOk = false;
                worstDetail += std::string(names[i]) + " vs " + names[j] + "=" + std::to_string(offScore) + "; ";
            }
        }
    }
    Check(crossConfusionOk, "11x11 built-in shape pairwise cross-confusion (<0.75)", worstDetail);
}

void TestFalsePositiveRejection() {
    // Prepare all 7 built-in shape rules at 2 fingers
    std::vector<GestureRule> shapeRules;
    for (int i = 0; i < kBuiltinShapeCount; ++i) {
        GestureRule r;
        r.id = static_cast<uint64_t>(i + 1);
        r.name = L"Shape";
        r.enabled = true;
        r.fingerCount = 2;
        r.kind = GestureKind::BuiltinShape;
        r.builtinShape = static_cast<BuiltinShapeType>(i);
        shapeRules.push_back(r);
    }

    // 1. Straight vertical 2-finger scroll with mild natural hand wobble must NOT match any shape.
    std::vector<Point2D> vScroll;
    for (int i = 0; i <= 25; ++i) {
        const float t = static_cast<float>(i) / 25.0f;
        vScroll.push_back({0.80f + 0.008f * std::sin(t * 6.0f), 0.20f + 0.55f * t});
    }
    const auto vRes = EvaluateGesture(2, vScroll, L"chrome.exe", shapeRules, 0.78f);
    Check(!vRes.matched, "Vertical 2-finger scroll rejects all shapes",
          "matched rule=" + std::to_string(vRes.ruleIndex) + " score=" + std::to_string(vRes.score));

    // 2. Straight horizontal scroll must NOT match any shape.
    const auto hScroll = MakeLine(0.30f, 0.50f, 1.10f, 0.51f, 25);
    const auto hRes = EvaluateGesture(2, hScroll, L"chrome.exe", shapeRules, 0.78f);
    Check(!hRes.matched, "Horizontal 2-finger scroll rejects all shapes");

    // 3. Tiny tap jitter must NOT trigger.
    const auto tinyTap = MakeLine(0.50f, 0.50f, 0.515f, 0.51f, 6);
    const auto tRes = EvaluateGesture(2, tinyTap, L"chrome.exe", shapeRules, 0.78f);
    Check(!tRes.matched, "Tiny tap jitter rejected");

    // 4. Pinch-to-zoom (two fingers spreading symmetrically, stationary centroid) must NOT trigger.
    MultiTouchStrokeTracker tracker;
    CompletedStroke completed;
    bool emitted = false;
    for (int i = 0; i <= 15; ++i) {
        const float d = 0.05f + 0.02f * static_cast<float>(i);
        TouchFrame f;
        f.timestampMs = static_cast<uint64_t>(i * 16);
        f.contacts = {{1, 0.80f - d, 0.50f}, {2, 0.80f + d, 0.50f}};
        if (tracker.PushFrame(f, completed)) emitted = true;
    }
    TouchFrame up;
    up.timestampMs = 300;
    if (tracker.PushFrame(up, completed)) emitted = true;
    Check(!emitted, "Pinch-to-zoom with stationary centroid rejected");
}

void TestDirectionSwipesAndCurvedRejection() {
    std::vector<GestureRule> rules;
    for (int i = 0; i < 4; ++i) {
        GestureRule r;
        r.id = static_cast<uint64_t>(i + 1);
        r.enabled = true;
        r.fingerCount = 3;
        r.kind = GestureKind::Direction;
        r.direction = static_cast<DirectionType>(i);
        rules.push_back(r);
    }

    Check(EvaluateGesture(3, MakeLine(0.5f, 0.7f, 0.51f, 0.3f), L"", rules).ruleIndex == 0, "3-finger Up");
    Check(EvaluateGesture(3, MakeLine(0.5f, 0.3f, 0.49f, 0.7f), L"", rules).ruleIndex == 1, "3-finger Down");
    Check(EvaluateGesture(3, MakeLine(0.9f, 0.5f, 0.4f, 0.52f), L"", rules).ruleIndex == 2, "3-finger Left");
    Check(EvaluateGesture(3, MakeLine(0.4f, 0.5f, 0.9f, 0.48f), L"", rules).ruleIndex == 3, "3-finger Right");

    // Curved S must NOT falsely match any straight direction swipe.
    const auto sStroke = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeS), 0.45f, 0.0f, 0.8f, 0.5f);
    Check(!EvaluateGesture(3, sStroke, L"", rules).matched, "Curved S rejects direction rules");
}

void TestAsyncLandingAndLifting() {
    MultiTouchStrokeTracker tracker;
    CompletedStroke completed;
    bool emitted = false;

    // Finger 1 lands first and drifts far away (lead-in must be discarded when finger 2 lands!)
    emitted |= tracker.PushFrame({100, 1.0f, {{1, 0.10f, 0.10f}}}, completed);
    emitted |= tracker.PushFrame({120, 1.0f, {{1, 0.30f, 0.10f}}}, completed);
    emitted |= tracker.PushFrame({145, 1.0f, {{1, 0.50f, 0.10f}}}, completed);

    // Finger 2 lands at t=145 -> peak becomes 2, centroid resets here and sweeps cleanly DOWN.
    for (int i = 0; i <= 10; ++i) {
        const float y = 0.25f + 0.04f * static_cast<float>(i);
        emitted |= tracker.PushFrame({
            static_cast<uint64_t>(160 + i * 16),
            1.0f,
            {{1, 0.70f, y}, {2, 0.80f, y}}
        }, completed);
    }

    // Finger 2 lifts early while finger 1 jumps right -> frozen centroid ignores this jump!
    emitted |= tracker.PushFrame({340, 1.0f, {{1, 1.40f, 0.90f}}}, completed);
    Check(!emitted, "Tracker waits until all fingers lift");

    // All fingers lift
    emitted = tracker.PushFrame({360, 1.0f, {}}, completed);
    Check(emitted, "Tracker emits on all-up");
    Check(completed.fingerCount == 2, "Peak finger count is 2");

    DirectionType dir = DirectionType::Up;
    float straightness = 0.0f;
    float netDist = 0.0f;
    const bool isDir = ClassifyDirection(completed.points, dir, straightness, netDist);
    Check(isDir && dir == DirectionType::Down,
          "Async lead-in & lift-off cleanly classifies as Down",
          "straightness=" + std::to_string(straightness));
}

void TestRulePrecedenceAndCustomShape() {
    GestureRule globalRule;
    globalRule.id = 1;
    globalRule.name = L"Global Down";
    globalRule.enabled = true;
    globalRule.fingerCount = 3;
    globalRule.kind = GestureKind::Direction;
    globalRule.direction = DirectionType::Down;

    GestureRule appRule;
    appRule.id = 2;
    appRule.name = L"App Down";
    appRule.enabled = true;
    appRule.fingerCount = 3;
    appRule.kind = GestureKind::Direction;
    appRule.direction = DirectionType::Down;
    appRule.targetProcess = L"firefox.exe";

    GestureRule disabledRule;
    disabledRule.id = 3;
    disabledRule.name = L"Disabled App Up";
    disabledRule.enabled = false;
    disabledRule.fingerCount = 3;
    disabledRule.kind = GestureKind::Direction;
    disabledRule.direction = DirectionType::Up;
    disabledRule.targetProcess = L"firefox.exe";

    const auto down = MakeLine(0.5f, 0.2f, 0.5f, 0.7f);
    const auto up = MakeLine(0.5f, 0.7f, 0.5f, 0.2f);
    const std::vector<GestureRule> rules = {globalRule, appRule, disabledRule};

    Check(EvaluateGesture(3, down, L"firefox.exe", rules).ruleIndex == 1, "App-specific rule beats global");
    Check(EvaluateGesture(3, down, L"notepad.exe", rules).ruleIndex == 0, "Wrong app falls back to global");
    Check(!EvaluateGesture(3, up, L"firefox.exe", rules).matched, "Disabled rule skipped");

    // Custom recorded shape (triangular checkmark/zigzag)
    GestureRule customRule;
    customRule.id = 4;
    customRule.name = L"Custom W";
    customRule.enabled = true;
    customRule.fingerCount = 2;
    customRule.kind = GestureKind::CustomShape;
    const std::vector<Point2D> wPoly = {
        {0.10f, 0.20f}, {0.30f, 0.85f}, {0.50f, 0.35f}, {0.70f, 0.85f}, {0.90f, 0.20f}
    };
    customRule.customPoints = NormalizeTemplate(wPoly);

    const auto wDrawn = TransformStroke(wPoly, 0.42f, -10.0f, 0.9f, 0.5f, 0.003f);
    const auto cRes = EvaluateGesture(2, wDrawn, L"", {customRule}, 0.78f);
    Check(cRes.matched && cRes.ruleIndex == 0, "Custom recorded W shape matches",
          "score=" + std::to_string(cRes.score));
}

void TestHidFrameAssembler() {
    HidFrameAssembler assembler;
    TouchFrame frame;

    // 1. Parallel report (2 active + 3 empty slots in one packet)
    const bool pOk = assembler.ProcessReport(
        2,
        {{1, true, 0.25f, 0.50f}, {2, true, 0.75f, 0.50f}, {0, false, 0, 0}, {0, false, 0, 0}, {0, false, 0, 0}},
        100, 16.0f / 9.0f, frame);
    Check(pOk && frame.contacts.size() == 2, "HID parallel report emits 2 contacts");

    // 2. Hybrid 2-packet report (3 fingers split across 2 packets: 2 + 1)
    const bool h1 = assembler.ProcessReport(
        3,
        {{1, true, 0.1f, 0.2f}, {2, true, 0.3f, 0.4f}},
        116, 1.5f, frame);
    Check(!h1, "HID hybrid packet 1 waits for remaining contact");

    const bool h2 = assembler.ProcessReport(
        0,
        {{3, true, 0.5f, 0.6f}},
        117, 1.5f, frame);
    Check(h2 && frame.contacts.size() == 3, "HID hybrid packet 2 emits combined 3 contacts");

    // 3. All-up report
    const bool upOk = assembler.ProcessReport(
        0,
        {{0, false, 0, 0}, {0, false, 0, 0}},
        140, 1.5f, frame);
    Check(upOk && frame.contacts.empty(), "HID all-up emits empty frame");

    // 4. Hybrid 2-packet all-up report (ContactCount=3, 2 tip-up slots + 1 tip-up slot)
    const bool hu1 = assembler.ProcessReport(
        3,
        {{1, false, 0.1f, 0.2f}, {2, false, 0.3f, 0.4f}},
        160, 1.5f, frame);
    Check(!hu1, "HID hybrid all-up packet 1 waits for final slot");
    const bool hu2 = assembler.ProcessReport(
        0,
        {{3, false, 0.5f, 0.6f}},
        161, 1.5f, frame);
    Check(hu2 && frame.contacts.empty(), "HID hybrid all-up packet 2 emits empty frame");
}

void TestConfigJsonRoundTrip() {
    AppConfig cfg;
    cfg.enabled = false;
    cfg.toastEnabled = true;
    cfg.minScore = 0.84f;
    cfg.nextRuleId = 42;

    GestureRule r;
    r.id = 7;
    r.name = L"测试\"中文\"规则\\路径";
    r.enabled = true;
    r.fingerCount = 2;
    r.kind = GestureKind::CustomShape;
    r.customPoints = {{0.1f, 0.2f}, {0.3f, 0.4f}, {0.5f, 0.6f}};
    r.targetProcess = L"example.exe";
    r.actionType = ActionType::Hotkey;
    r.hotkey = {true, true, true, false, 'Q'};
    r.commandPath = L"C:\\Tools\\App.exe";
    r.commandArgs = L"--flag \"value\"";
    cfg.rules.push_back(r);

    const std::string json = SerializeConfigJson(cfg);
    AppConfig loaded;
    std::wstring err;
    const bool ok = DeserializeConfigJson(json, loaded, err);
    Check(ok, "Config JSON round-trip parses");
    Check(loaded.enabled == cfg.enabled && loaded.toastEnabled == cfg.toastEnabled &&
          std::fabs(loaded.minScore - cfg.minScore) < 0.001f && loaded.nextRuleId == cfg.nextRuleId,
          "Config JSON scalar fields match");
    Check(loaded.rules.size() == 1 && loaded.rules[0].name == r.name &&
          loaded.rules[0].targetProcess == r.targetProcess &&
          loaded.rules[0].customPoints.size() == 3 &&
          loaded.rules[0].hotkey.ctrl && loaded.rules[0].hotkey.alt &&
          loaded.rules[0].hotkey.shift && !loaded.rules[0].hotkey.win &&
          loaded.rules[0].hotkey.vk == 'Q' &&
          loaded.rules[0].commandPath == r.commandPath &&
          loaded.rules[0].commandArgs == r.commandArgs,
          "Config JSON rule fields & escaping match");
}

void TestLegacyEdgeConfigMigration() {
    const std::string legacyJson =
        "{"
        "\"enabled\":true,"
        "\"rules\":["
        "{\"id\":1,\"name\":\"旧边缘\",\"enabled\":true,\"fingerCount\":1,\"kind\":3,\"edgeGesture\":1,\"triggerChannel\":0},"
        "{\"id\":2,\"name\":\"保留规则\",\"enabled\":true,\"fingerCount\":1,\"kind\":1,\"builtinShape\":2,\"triggerChannel\":3,\"actionType\":0,\"hotkey\":{\"win\":true,\"vk\":76}}"
        "]"
        "}";
    AppConfig loaded;
    std::wstring err;
    const bool ok = DeserializeConfigJson(legacyJson, loaded, err);
    Check(ok && loaded.rules.size() == 1 && loaded.rules[0].id == 2 &&
          loaded.rules[0].kind == GestureKind::BuiltinShape &&
          loaded.rules[0].builtinShape == BuiltinShapeType::ShapeL,
          "Legacy kind=3 EdgeNavigation rule is skipped silently on JSON load");
}

void TestCommonPresetsAndDefaults() {
    AppConfig cfg;
    PopulateFirstRunDefaultRules(cfg);
    Check(cfg.rules.size() == 18, "First-run defaults populate 18 core rules",
          "count=" + std::to_string(cfg.rules.size()));

    // Verify all 18 defaults are mutually distinct and include key actions.
    bool zeroConflict = true;
    bool hasCheatSheetToggle = false;
    bool hasRedTouchKb = false;
    bool hasRedVirtualTouchpad = false;
    bool hasRedChevronRight = false;
    int defaultGreen = 0, defaultYellow = 0, defaultRed = 0, defaultDirect = 0;
    for (size_t i = 0; i < cfg.rules.size(); ++i) {
        const auto& r = cfg.rules[i];
        AppConfig others;
        for (size_t j = 0; j < cfg.rules.size(); ++j) {
            if (i != j) others.rules.push_back(cfg.rules[j]);
        }
        if (HasSameGestureAndScope(others, r)) {
            zeroConflict = false;
        }
        if (r.triggerChannel == TriggerChannel::Green) ++defaultGreen;
        else if (r.triggerChannel == TriggerChannel::Yellow) ++defaultYellow;
        else if (r.triggerChannel == TriggerChannel::Red) ++defaultRed;
        else ++defaultDirect;

        if (r.actionType == ActionType::ToggleCheatSheet &&
            r.triggerChannel == TriggerChannel::Green &&
            r.fingerCount == 1 &&
            r.kind == GestureKind::BuiltinShape &&
            r.builtinShape == BuiltinShapeType::ShapeO) {
            hasCheatSheetToggle = true;
        }
        if (r.actionType == ActionType::ToggleTouchKeyboard &&
            r.triggerChannel == TriggerChannel::Red &&
            r.fingerCount == 1 &&
            r.kind == GestureKind::Direction &&
            r.direction == DirectionType::Up) {
            hasRedTouchKb = true;
        }
        if (r.actionType == ActionType::ToggleVirtualTouchpad &&
            r.triggerChannel == TriggerChannel::Red &&
            r.fingerCount == 1 &&
            r.kind == GestureKind::Direction &&
            r.direction == DirectionType::Down) {
            hasRedVirtualTouchpad = true;
        }
        if (r.triggerChannel == TriggerChannel::Red &&
            r.fingerCount == 1 &&
            r.kind == GestureKind::BuiltinShape &&
            r.builtinShape == BuiltinShapeType::ChevronRight) {
            hasRedChevronRight = true;
        }
    }
    Check(zeroConflict, "First-run defaults have zero internal gesture conflicts");
    Check(defaultGreen == 7 && defaultYellow == 5 && defaultRed == 6 && defaultDirect == 0,
          "First-run defaults comprise Green 7 / Yellow 5 / Red 6 / Direct 0",
          "g=" + std::to_string(defaultGreen) + " y=" + std::to_string(defaultYellow) +
          " r=" + std::to_string(defaultRed) + " d=" + std::to_string(defaultDirect));
    Check(hasCheatSheetToggle, "First-run defaults include Green 1-finger O cheat-sheet toggle");
    Check(hasRedTouchKb && hasRedVirtualTouchpad && hasRedChevronRight,
          "First-run defaults include Red Up touch keyboard, Red Down virtual touchpad, and Red ChevronRight");

    // Verify AddSelectedPresets deduplicates cleanly (0=复制, 1=粘贴, 2=撤销, 3=重做, 8=手势说明悬浮窗).
    size_t skipped = 0;
    const size_t addedDup = AddSelectedPresets(cfg, {0, 1, 2, 3, 8}, skipped);
    Check(addedDup == 0 && skipped == 5 && cfg.rules.size() == 18,
          "AddSelectedPresets skips duplicate gestures cleanly");

    // Adding a mix succeeds for new preset (4=全选) while skipping duplicate (0=复制).
    const size_t addedMix = AddSelectedPresets(cfg, {0, 4}, skipped);
    Check(addedMix == 1 && skipped == 1 && cfg.rules.size() == 19,
          "AddSelectedPresets adds new preset and skips duplicate");

    // Verify redesigned 46-rule catalog breakdown (Green 17 / Yellow 12 / Red 10 / Mouse 7) and zero duplicate names.
    const auto& catalog = GetCommonPresetCatalog();
    size_t replaceIdx = catalog.size();
    int greenCount = 0, yellowCount = 0, redCount = 0, mouseCount = 0, directCount = 0;
    bool zeroNameDup = true;
    for (size_t i = 0; i < catalog.size(); ++i) {
        const std::wstring cat = catalog[i].category;
        if (catalog[i].rule.triggerChannel == TriggerChannel::None) ++directCount;
        if (cat == L"绿键 · 编辑导航与选区") ++greenCount;
        else if (cat == L"黄键 · 标签浏览与编辑控制") ++yellowCount;
        else if (cat == L"红键 · 窗口与系统控制") {
            ++redCount;
            if (catalog[i].rule.builtinShape == BuiltinShapeType::ChevronRight) {
                replaceIdx = i;
            }
        } else if (cat == L"鼠标 · 点击与自然滚动") {
            ++mouseCount;
        }
        for (size_t j = i + 1; j < catalog.size(); ++j) {
            if (catalog[i].rule.name == catalog[j].rule.name) {
                zeroNameDup = false;
            }
        }
    }
    const auto& quick = GetQuickHotkeyPresets();
    int quickArrows = 0;
    int quickShiftArrows = 0;
    for (const auto& q : quick) {
        if (q.hotkey.vk == VK_UP || q.hotkey.vk == VK_DOWN || q.hotkey.vk == VK_LEFT || q.hotkey.vk == VK_RIGHT) {
            if (q.hotkey.shift) ++quickShiftArrows;
            else ++quickArrows;
        }
    }
    AppConfig fullCatCfg;
    std::vector<size_t> allCatIdx(catalog.size());
    for (size_t i = 0; i < catalog.size(); ++i) allCatIdx[i] = i;
    size_t catSkipped = 0;
    const size_t catAdded = AddSelectedPresets(fullCatCfg, allCatIdx, catSkipped);
    Check(catalog.size() == 46 && greenCount == 17 && yellowCount == 12 && redCount == 10 &&
          mouseCount == 7 && directCount == 0 && zeroNameDup &&
          catAdded == 46 && catSkipped == 0 &&
          quickArrows == 4 && quickShiftArrows == 4,
          "46-rule catalog breakdown (17/12/10/7 mouse, 0 conflict) and quick arrows verified",
          "cat=" + std::to_string(catalog.size()) + " g=" + std::to_string(greenCount) +
          " y=" + std::to_string(yellowCount) + " r=" + std::to_string(redCount) +
          " m=" + std::to_string(mouseCount) + " added=" + std::to_string(catAdded));

    // Verify replaceConflicts=true overwrites a conflicting user rule in-place (Red ChevronRight).
    if (replaceIdx < catalog.size()) {
        AppConfig conflictCfg;
        GestureRule existing;
        existing.id = conflictCfg.nextRuleId++;
        existing.name = L"旧右尖角规则";
        existing.enabled = true;
        existing.fingerCount = 1;
        existing.triggerChannel = TriggerChannel::Red;
        existing.kind = GestureKind::BuiltinShape;
        existing.builtinShape = BuiltinShapeType::ChevronRight;
        conflictCfg.rules.push_back(existing);
        const size_t beforeCount = conflictCfg.rules.size();
        size_t repSkipped = 0;
        const size_t repAdded = AddSelectedPresets(conflictCfg, {replaceIdx}, repSkipped, true);
        bool replacedOk = false;
        for (const auto& r : conflictCfg.rules) {
            if (r.triggerChannel == TriggerChannel::Red &&
                r.kind == GestureKind::BuiltinShape &&
                r.builtinShape == BuiltinShapeType::ChevronRight &&
                r.name == L"下一应用") {
                replacedOk = true;
            }
        }
        Check(repAdded == 1 && repSkipped == 0 && conflictCfg.rules.size() == beforeCount && replacedOk,
              "AddSelectedPresets with replaceConflicts=true replaces matching gesture");
    } else {
        Check(false, "Locate Red ChevronRight preset index");
    }
}

void TestRealHandwritingAndFlicker() {
    auto makeCircleStroke = [](float startDeg, bool clockwise, int segs = 32) {
        constexpr float kPi = 3.14159265358979323846f;
        const float startRad = startDeg * kPi / 180.0f;
        const float sweepRad = (clockwise ? 2.0f : -2.0f) * kPi;
        std::vector<Point2D> pts;
        pts.reserve(static_cast<size_t>(segs + 1));
        for (int i = 0; i <= segs; ++i) {
            const float a = startRad + sweepRad * static_cast<float>(i) / static_cast<float>(segs);
            const float rx = 0.40f + 0.03f * std::sin(a * 2.0f);
            const float ry = 0.43f;
            pts.push_back({0.5f + rx * std::cos(a), 0.5f + ry * std::sin(a)});
        }
        return pts;
    };

    GestureRule oRule2;
    oRule2.id = 1;
    oRule2.name = L"Refresh";
    oRule2.enabled = true;
    oRule2.fingerCount = 2;
    oRule2.kind = GestureKind::BuiltinShape;
    oRule2.builtinShape = BuiltinShapeType::ShapeO;

    const auto oCcw12 = TransformStroke(makeCircleStroke(-90.0f, false), 0.36f, 8.0f, 0.7f, 0.5f, 0.003f);
    const auto r1 = EvaluateGesture(2, oCcw12, L"chrome.exe", {oRule2}, 0.72f);
    Check(r1.matched && r1.score >= 0.80f, "Handwritten CCW O from 12 o'clock",
          "score=" + std::to_string(r1.score));

    const auto oCcw3 = TransformStroke(makeCircleStroke(0.0f, false), 0.34f, -10.0f, 0.8f, 0.5f, 0.003f);
    const auto r2 = EvaluateGesture(2, oCcw3, L"chrome.exe", {oRule2}, 0.72f);
    Check(r2.matched && r2.score >= 0.80f, "Handwritten CCW O from 3 o'clock",
          "score=" + std::to_string(r2.score));

    const auto oCw6 = TransformStroke(makeCircleStroke(90.0f, true), 0.38f, 11.0f, 0.75f, 0.5f, 0.003f);
    const auto r3 = EvaluateGesture(2, oCw6, L"chrome.exe", {oRule2}, 0.72f);
    Check(r3.matched && r3.score >= 0.80f, "Handwritten CW O from 6 o'clock",
          "score=" + std::to_string(r3.score));

    // Uneven handwritten Z (shorter top leg, longer bottom leg, slight slant)
    GestureRule zRule;
    zRule.id = 2;
    zRule.name = L"Undo";
    zRule.enabled = true;
    zRule.fingerCount = 2;
    zRule.kind = GestureKind::BuiltinShape;
    zRule.builtinShape = BuiltinShapeType::ShapeZ;
    const std::vector<Point2D> unevenZ = {
        {0.20f, 0.14f}, {0.42f, 0.13f}, {0.68f, 0.15f}, {0.75f, 0.16f},
        {0.58f, 0.34f}, {0.38f, 0.56f}, {0.20f, 0.78f}, {0.14f, 0.85f},
        {0.34f, 0.86f}, {0.62f, 0.84f}, {0.88f, 0.85f}
    };
    const auto zDrawn = TransformStroke(unevenZ, 0.36f, 6.0f, 0.8f, 0.5f, 0.002f);
    const auto rz = EvaluateGesture(2, zDrawn, L"notepad.exe", {zRule}, 0.72f);
    Check(rz.matched && rz.score >= 0.78f, "Uneven handwritten Z matches",
          "score=" + std::to_string(rz.score));

    // Rounded/uneven handwritten W
    GestureRule wRule;
    wRule.id = 3;
    wRule.name = L"CloseTab";
    wRule.enabled = true;
    wRule.fingerCount = 2;
    wRule.kind = GestureKind::BuiltinShape;
    wRule.builtinShape = BuiltinShapeType::ShapeW;
    const std::vector<Point2D> roundedW = {
        {0.09f, 0.19f}, {0.17f, 0.62f}, {0.26f, 0.84f}, {0.35f, 0.81f},
        {0.44f, 0.56f}, {0.50f, 0.48f}, {0.57f, 0.58f}, {0.66f, 0.83f},
        {0.75f, 0.82f}, {0.84f, 0.59f}, {0.91f, 0.19f}
    };
    const auto wDrawn = TransformStroke(roundedW, 0.38f, -5.0f, 0.8f, 0.5f, 0.002f);
    const auto rw = EvaluateGesture(2, wDrawn, L"firefox.exe", {wRule}, 0.72f);
    Check(rw.matched && rw.score >= 0.78f, "Rounded uneven handwritten W matches",
          "score=" + std::to_string(rw.score));

    // 3-finger O with 2-frame (32ms) finger-3 contact drop mid-circle (3 -> 2 -> 3)
    MultiTouchStrokeTracker tracker;
    CompletedStroke completed;
    bool emitted = false;
    const auto circle3 = makeCircleStroke(-90.0f, false, 24);
    for (size_t i = 0; i < circle3.size(); ++i) {
        const float cx = 0.8f + (circle3[i].x - 0.5f) * 0.36f;
        const float cy = 0.5f + (circle3[i].y - 0.5f) * 0.36f;
        TouchFrame f;
        f.timestampMs = 100 + static_cast<uint64_t>(i) * 16;
        f.aspectRatio = 16.0f / 9.0f;
        if (i == 10 || i == 11) {
            // Brief finger-3 drop flicker (32ms total)
            f.contacts = {{1, cx - 0.04f, cy}, {2, cx, cy}};
        } else {
            f.contacts = {{1, cx - 0.04f, cy}, {2, cx, cy}, {3, cx + 0.04f, cy}};
        }
        if (tracker.PushFrame(f, completed)) {
            emitted = true;
        }
    }
    TouchFrame allUp;
    allUp.timestampMs = 100 + static_cast<uint64_t>(circle3.size()) * 16 + 16;
    allUp.aspectRatio = 16.0f / 9.0f;
    if (tracker.PushFrame(allUp, completed)) {
        emitted = true;
    }

    GestureRule oRule3 = oRule2;
    oRule3.id = 4;
    oRule3.name = L"CheatSheet";
    oRule3.fingerCount = 3;
    oRule3.actionType = ActionType::ToggleCheatSheet;
    const auto r3f = EvaluateCompletedStroke(completed, L"explorer.exe", {oRule3}, 0.72f);
    Check(emitted && completed.fingerCount == 3 && r3f.matched && r3f.score >= 0.80f,
          "3-finger O survives 32ms contact flicker (3->2->3)",
          "fingers=" + std::to_string(completed.fingerCount) + " score=" + std::to_string(r3f.score));
}

void TestReverseShapesAnd13x13Matrix() {
    struct Entry {
        BuiltinShapeType shape;
        bool reversed;
        const char* name;
    };
    const std::vector<Entry> entries = {
        {BuiltinShapeType::ShapeS, false, "S"},
        {BuiltinShapeType::ShapeZ, false, "Z"},
        {BuiltinShapeType::ShapeL, false, "L"},
        {BuiltinShapeType::ShapeO, false, "O"},
        {BuiltinShapeType::ShapeV, false, "V"},
        {BuiltinShapeType::ShapeC, false, "C"},
        {BuiltinShapeType::ShapeW, false, "W"},
        {BuiltinShapeType::ShapeS, true, "revS"},
        {BuiltinShapeType::ShapeZ, true, "revZ"},
        {BuiltinShapeType::ShapeL, true, "revL"},
        {BuiltinShapeType::ShapeV, true, "revV"},
        {BuiltinShapeType::ShapeC, true, "revC"},
        {BuiltinShapeType::ShapeW, true, "revW"},
    };

    // Reverse Z and Reverse W direct match + forward rejection
    auto scoreAgainst = [](const std::vector<Point2D>& drawn, BuiltinShapeType shape, bool rev) {
        const auto norm = NormalizeTemplate(drawn);
        const float aspect = ComputeAspectRatio(drawn);
        float best = 0.0f;
        for (const auto& tpl : GetBuiltinShapeVariants(shape, rev)) {
            const float sc = MatchShapeScore(norm, tpl, true, aspect);
            if (sc > best) best = sc;
        }
        return best;
    };

    const auto revZ = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeZ, true), 0.36f, 8.0f, 0.7f, 0.5f, 0.003f);
    const auto revW = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeW, true), 0.38f, -8.0f, 0.7f, 0.5f, 0.003f);
    const float revZSelf = scoreAgainst(revZ, BuiltinShapeType::ShapeZ, true);
    const float revZVsFwd = scoreAgainst(revZ, BuiltinShapeType::ShapeZ, false);
    const float revWSelf = scoreAgainst(revW, BuiltinShapeType::ShapeW, true);
    const float revWVsFwd = scoreAgainst(revW, BuiltinShapeType::ShapeW, false);
    Check(revZSelf >= 0.80f && revZVsFwd < 0.25f, "Reverse Z matches (>=0.80) and rejects forward Z (<0.25)",
          "self=" + std::to_string(revZSelf) + " vsFwd=" + std::to_string(revZVsFwd));
    Check(revWSelf >= 0.80f && revWVsFwd < 0.25f, "Reverse W matches (>=0.80) and rejects forward W (<0.25)",
          "self=" + std::to_string(revWSelf) + " vsFwd=" + std::to_string(revWVsFwd));

    bool matrixOk = true;
    std::string worst;
    for (size_t i = 0; i < entries.size(); ++i) {
        const auto drawn = TransformStroke(
            GetBuiltinShapeRaw(entries[i].shape, entries[i].reversed),
            0.35f, (i % 2 == 0) ? 12.0f : -12.0f, 0.8f, 0.5f, 0.003f);
        const float selfScore = scoreAgainst(drawn, entries[i].shape, entries[i].reversed);
        if (selfScore < 0.80f) {
            matrixOk = false;
            worst += std::string(entries[i].name) + " self=" + std::to_string(selfScore) + "; ";
        }
        for (size_t j = 0; j < entries.size(); ++j) {
            if (i == j) continue;
            const float off = scoreAgainst(drawn, entries[j].shape, entries[j].reversed);
            if (off >= 0.75f) {
                matrixOk = false;
                worst += std::string(entries[i].name) + " vs " + entries[j].name + "=" + std::to_string(off) + "; ";
            }
        }
    }
    Check(matrixOk, "13x13 forward+reverse built-in shape cross-confusion (<0.75)", worst);
}

void TestTriggerChannelAndForceFinish() {
    // 1. TriggerChannel isolation
    GestureRule gUndo;
    gUndo.id = 1;
    gUndo.name = L"GreenUndo";
    gUndo.enabled = true;
    gUndo.fingerCount = 1;
    gUndo.triggerChannel = TriggerChannel::Green;
    gUndo.kind = GestureKind::BuiltinShape;
    gUndo.builtinShape = BuiltinShapeType::ShapeZ;

    GestureRule gRedo = gUndo;
    gRedo.id = 2;
    gRedo.name = L"GreenRedo";
    gRedo.reverseShape = true;

    GestureRule rClose;
    rClose.id = 3;
    rClose.name = L"RedClose";
    rClose.enabled = true;
    rClose.fingerCount = 1;
    rClose.triggerChannel = TriggerChannel::Red;
    rClose.kind = GestureKind::BuiltinShape;
    rClose.builtinShape = BuiltinShapeType::ShapeW;

    const std::vector<GestureRule> rules = {gUndo, gRedo, rClose};

    CompletedStroke cs;
    cs.fingerCount = 1;
    cs.screenAspect = 16.0f / 9.0f;
    cs.triggerChannel = TriggerChannel::Green;
    cs.points = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeZ, false), 0.35f, 5.0f, 0.8f, 0.5f);
    Check(EvaluateCompletedStroke(cs, L"notepad.exe", rules, 0.72f).ruleIndex == 0,
          "Green 1-finger Z matches Green Undo");

    cs.points = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeZ, true), 0.35f, 5.0f, 0.8f, 0.5f);
    Check(EvaluateCompletedStroke(cs, L"notepad.exe", rules, 0.72f).ruleIndex == 1,
          "Green 1-finger reverse Z matches Green Redo");

    cs.triggerChannel = TriggerChannel::Red;
    cs.points = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeW, false), 0.35f, -5.0f, 0.8f, 0.5f);
    Check(EvaluateCompletedStroke(cs, L"notepad.exe", rules, 0.72f).ruleIndex == 2,
          "Red 1-finger W matches Red Close");

    cs.triggerChannel = TriggerChannel::None;
    cs.fingerCount = 2;
    cs.points = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ShapeZ, false), 0.35f, 5.0f, 0.8f, 0.5f);
    Check(!EvaluateCompletedStroke(cs, L"notepad.exe", rules, 0.72f).matched,
          "None 2-finger Z does not match Green channel rule");

    // 2. Single-finger anywhere tracker + ForceFinish
    MultiTouchStrokeTracker chTracker;
    chTracker.SetAllowSingleFingerAnywhere(true);
    CompletedStroke emittedStroke;
    bool emitted = false;
    for (int i = 0; i < 6; ++i) {
        TouchFrame f;
        f.timestampMs = 100 + static_cast<uint64_t>(i) * 16;
        f.aspectRatio = 1.5f;
        f.contacts = {{7, 0.70f + 0.04f * static_cast<float>(i), 0.50f}};
        emitted |= chTracker.PushFrame(f, emittedStroke);
    }
    Check(!emitted, "Channel tracker keeps accumulating before release");
    const bool forced = chTracker.ForceFinish(200, emittedStroke);
    Check(forced && emittedStroke.fingerCount == 1 && emittedStroke.points.size() >= 2,
          "Channel tracker ForceFinish emits mid-screen 1-finger stroke");

    // 3. JSON round-trip for triggerBar* and triggerChannel/reverseShape/ToggleVirtualTouchpad + minimal & legacy dockRight fallback
    AppConfig cfg;
    cfg.triggerBarVisible = false;
    cfg.triggerBarCollapsed = true;
    cfg.triggerBarXRatio = 0.37f;
    cfg.triggerBarYRatio = 0.73f;
    GestureRule rTouchpad = rClose;
    rTouchpad.id = 4;
    rTouchpad.actionType = ActionType::ToggleVirtualTouchpad;
    cfg.rules = {gRedo, rTouchpad};

    AppConfig loaded;
    std::wstring err;
    const bool ok = DeserializeConfigJson(SerializeConfigJson(cfg), loaded, err);
    Check(ok && !loaded.triggerBarVisible && loaded.triggerBarCollapsed &&
          std::fabs(loaded.triggerBarXRatio - 0.37f) < 0.002f &&
          std::fabs(loaded.triggerBarYRatio - 0.73f) < 0.002f &&
          loaded.rules.size() == 2 &&
          loaded.rules[0].triggerChannel == TriggerChannel::Green && loaded.rules[0].reverseShape &&
          loaded.rules[1].triggerChannel == TriggerChannel::Red && !loaded.rules[1].reverseShape &&
          loaded.rules[1].actionType == ActionType::ToggleVirtualTouchpad,
          "Config JSON round-trip preserves triggerBarX/Y, triggerChannel, reverseShape, and ToggleVirtualTouchpad");

    AppConfig minimal;
    const bool minimalOk = DeserializeConfigJson("{\"enabled\":true,\"rules\":[]}", minimal, err);
    Check(minimalOk && minimal.triggerBarVisible && !minimal.triggerBarCollapsed &&
          std::fabs(minimal.triggerBarXRatio - 0.02f) < 0.002f &&
          std::fabs(minimal.triggerBarYRatio - 0.50f) < 0.002f,
          "Minimal JSON falls back to default triggerBar settings");

    AppConfig oldDock;
    const bool oldDockOk = DeserializeConfigJson("{\"triggerBarDockRight\":true,\"rules\":[]}", oldDock, err);
    Check(oldDockOk && oldDock.triggerBarXRatio >= 0.90f,
          "Old triggerBarDockRight=true maps to right-side triggerBarXRatio");

    // 4. Channel cheat-sheet filtering
    AppConfig csCfg;
    GestureRule appGreen = gUndo;
    appGreen.id = 10;
    appGreen.name = L"AppGreen";
    appGreen.targetProcess = L"code.exe";
    GestureRule disabledGreen = gUndo;
    disabledGreen.id = 11;
    disabledGreen.enabled = false;
    csCfg.rules = {gUndo, appGreen, rClose, disabledGreen};
    const auto gEntries = CollectChannelCheatSheetEntries(csCfg, L"code.exe", TriggerChannel::Green);
    Check(gEntries.size() == 2 && gEntries[0].nameText == L"AppGreen" && gEntries[0].appSpecific &&
          gEntries[0].gestureText.find(L"[绿]") == std::wstring::npos &&
          gEntries[0].gestureText.rfind(L"1指 ", 0) == 0,
          "CollectChannelCheatSheetEntries filters by channel/app and omits redundant [绿] badge");
}

void TestCheatSheetFilteringAndCustomHint() {
    AppConfig cfg;
    PopulateFirstRunDefaultRules(cfg);

    // Add app-specific rule for chrome.exe, another for notepad.exe, and a disabled rule.
    GestureRule chromeRule;
    chromeRule.id = cfg.nextRuleId++;
    chromeRule.name = L"Chrome专属";
    chromeRule.enabled = true;
    chromeRule.fingerCount = 2;
    chromeRule.kind = GestureKind::BuiltinShape;
    chromeRule.builtinShape = BuiltinShapeType::ShapeL;
    chromeRule.targetProcess = L"chrome.exe";
    chromeRule.actionType = ActionType::Hotkey;
    chromeRule.hotkey = {true, false, false, false, 'T'};
    cfg.rules.push_back(chromeRule);

    GestureRule notepadRule;
    notepadRule.id = cfg.nextRuleId++;
    notepadRule.name = L"Notepad专属";
    notepadRule.enabled = true;
    notepadRule.fingerCount = 2;
    notepadRule.kind = GestureKind::BuiltinShape;
    notepadRule.builtinShape = BuiltinShapeType::ShapeL;
    notepadRule.targetProcess = L"notepad.exe";
    notepadRule.actionType = ActionType::Hotkey;
    notepadRule.hotkey = {true, false, false, false, 'N'};
    cfg.rules.push_back(notepadRule);

    GestureRule disabledRule;
    disabledRule.id = cfg.nextRuleId++;
    disabledRule.name = L"已禁用规则";
    disabledRule.enabled = false;
    disabledRule.fingerCount = 3;
    disabledRule.kind = GestureKind::Direction;
    disabledRule.direction = DirectionType::Up;
    cfg.rules.push_back(disabledRule);

    std::wstring toggleHint;
    const auto entries = CollectActiveCheatSheetEntries(cfg, L"chrome.exe", toggleHint);
    Check(entries.size() == 1 && entries[0].nameText == L"Chrome专属" && entries[0].appSpecific,
          "Full CheatSheet shows only direct-touch rules, app-specific first, excluding color channels");
    Check(toggleHint == L"[绿] 1指 画 O", "CheatSheet default toggle hint is [绿] 1指 画 O");

    // Customize toggle rule to 2指 画 L and verify hint updates dynamically.
    for (auto& r : cfg.rules) {
        if (r.actionType == ActionType::ToggleCheatSheet) {
            r.triggerChannel = TriggerChannel::None;
            r.fingerCount = 2;
            r.kind = GestureKind::BuiltinShape;
            r.builtinShape = BuiltinShapeType::ShapeL;
        }
    }
    CollectActiveCheatSheetEntries(cfg, L"chrome.exe", toggleHint);
    Check(toggleHint == L"2指 画 L", "CheatSheet toggle hint updates when user customizes gesture");

    // JSON round-trip preserves ActionType::ToggleCheatSheet.
    AppConfig roundTrip;
    std::wstring err;
    const bool ok = DeserializeConfigJson(SerializeConfigJson(cfg), roundTrip, err);
    bool foundToggle = false;
    for (const auto& r : roundTrip.rules) {
        if (r.actionType == ActionType::ToggleCheatSheet && r.fingerCount == 2 &&
            r.builtinShape == BuiltinShapeType::ShapeL) {
            foundToggle = true;
        }
    }
    Check(ok && foundToggle, "Config JSON preserves ActionType::ToggleCheatSheet");
}

void TestContinuousArrowAndJoystickHint() {
    // 1. Quick straight swipe (0.09) must NOT engage continuous mode.
    {
        ContinuousArrowController ctl;
        bool engaged = false;
        for (int i = 0; i <= 9; ++i) {
            const auto ev = ctl.OnPoint({0.50f + 0.01f * static_cast<float>(i), 0.50f},
                                        100 + static_cast<uint64_t>(i) * 15);
            if (ev.engaged || ev.fireNow) engaged = true;
        }
        Check(!engaged, "Quick straight swipe (0.09) does not engage continuous arrow mode");
    }

    // 2. Handwritten Z, W, O, C must NOT engage continuous arrow mode.
    {
        const BuiltinShapeType shapes[4] = {
            BuiltinShapeType::ShapeZ, BuiltinShapeType::ShapeW,
            BuiltinShapeType::ShapeO, BuiltinShapeType::ShapeC
        };
        bool anyEngaged = false;
        for (BuiltinShapeType s : shapes) {
            const auto pts = TransformStroke(GetBuiltinShapeRaw(s, false), 0.28f, 0.0f, 0.8f, 0.5f);
            ContinuousArrowController ctl;
            for (size_t i = 0; i < pts.size(); ++i) {
                const auto ev = ctl.OnPoint(pts[i], 100 + static_cast<uint64_t>(i) * 16);
                if (ev.engaged) anyEngaged = true;
            }
        }
        Check(!anyEngaged, "Handwritten Z/W/O/C never engage continuous arrow mode");
    }

    // 3. Long straight right drag (0.00 -> 0.35) engages and emits multiple Right steps.
    {
        ContinuousArrowController ctl;
        int rightFires = 0;
        for (int i = 0; i <= 35; ++i) {
            const auto ev = ctl.OnPoint({0.50f + 0.01f * static_cast<float>(i), 0.50f},
                                        100 + static_cast<uint64_t>(i) * 16);
            if (ev.fireNow && ev.direction == DirectionType::Right) {
                ++rightFires;
            }
        }
        Check(ctl.IsEngaged() && rightFires >= 4,
              "Long straight right drag engages and fires multiple Right steps",
              "fires=" + std::to_string(rightFires));
    }

    // 4. Live 4-way scrubbing without lifting (Right -> Left -> Down -> Up).
    {
        ContinuousArrowController ctl;
        std::vector<DirectionType> seq;
        auto pushSeq = [&](float x0, float y0, float x1, float y1, int steps, uint64_t& t) {
            for (int i = 1; i <= steps; ++i) {
                const float f = static_cast<float>(i) / static_cast<float>(steps);
                const auto ev = ctl.OnPoint({x0 + (x1 - x0) * f, y0 + (y1 - y0) * f}, t);
                t += 16;
                if (ev.fireNow) {
                    if (seq.empty() || seq.back() != ev.direction) {
                        seq.push_back(ev.direction);
                    }
                }
            }
        };
        uint64_t t = 100;
        ctl.OnPoint({0.50f, 0.50f}, t);
        t += 16;
        pushSeq(0.50f, 0.50f, 0.78f, 0.50f, 18, t);
        pushSeq(0.78f, 0.50f, 0.62f, 0.50f, 10, t);
        pushSeq(0.62f, 0.50f, 0.62f, 0.64f, 10, t);
        pushSeq(0.62f, 0.64f, 0.62f, 0.50f, 10, t);
        Check(seq.size() == 4 &&
              seq[0] == DirectionType::Right &&
              seq[1] == DirectionType::Left &&
              seq[2] == DirectionType::Down &&
              seq[3] == DirectionType::Up,
              "Live 4-way continuous scrubbing emits Right -> Left -> Down -> Up",
              "seqLen=" + std::to_string(seq.size()));
    }

    // 5. Swipe-and-hold engages on OnTick and repeats steadily.
    {
        ContinuousArrowController ctl;
        for (int i = 0; i <= 8; ++i) {
            ctl.OnPoint({0.50f + 0.01f * static_cast<float>(i), 0.50f},
                        100 + static_cast<uint64_t>(i) * 16);
        }
        const uint64_t lastMove = 100 + 8 * 16;
        const auto e1 = ctl.OnTick(lastMove + 200);
        const auto e2 = ctl.OnTick(lastMove + 290);
        const auto e3 = ctl.OnTick(lastMove + 380);
        Check(e1.engaged && e1.fireNow && e1.direction == DirectionType::Right &&
              e2.fireNow && e3.fireNow,
              "Swipe-and-hold engages hold-repeat and fires repeated Right steps");
    }

    // 6. FindMatchingArrowDirectionRule matches Green 1F arrows, Green 2F Shift+arrows, Yellow 2F Backspace/Delete,
    //    and skips Yellow 2F Enter/Esc & Red actions.
    {
        AppConfig cfg;
        const auto& catalog = GetCommonPresetCatalog();
        std::vector<size_t> allIdx(catalog.size());
        for (size_t i = 0; i < catalog.size(); ++i) allIdx[i] = i;
        size_t skipped = 0;
        AddSelectedPresets(cfg, allIdx, skipped);

        const int g1Left = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Green, 1, DirectionType::Left, L"notepad.exe");
        const int g2Up = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Green, 2, DirectionType::Up, L"notepad.exe");
        const int y2Left = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Yellow, 2, DirectionType::Left, L"notepad.exe");
        const int y2Right = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Yellow, 2, DirectionType::Right, L"notepad.exe");
        const int y2Up = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Yellow, 2, DirectionType::Up, L"notepad.exe");
        const int y2Down = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Yellow, 2, DirectionType::Down, L"notepad.exe");
        const int r1Up = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Red, 1, DirectionType::Up, L"notepad.exe");
        Check(g1Left >= 0 && cfg.rules[static_cast<size_t>(g1Left)].hotkey.vk == VK_LEFT &&
              !cfg.rules[static_cast<size_t>(g1Left)].hotkey.shift &&
              g2Up >= 0 && cfg.rules[static_cast<size_t>(g2Up)].hotkey.vk == VK_UP &&
              cfg.rules[static_cast<size_t>(g2Up)].hotkey.shift &&
              y2Left >= 0 && cfg.rules[static_cast<size_t>(y2Left)].hotkey.vk == VK_BACK &&
              y2Right >= 0 && cfg.rules[static_cast<size_t>(y2Right)].hotkey.vk == VK_DELETE &&
              y2Up == -1 && y2Down == -1 && r1Up == -1,
              "FindMatchingArrowDirectionRule matches Green 1F/2F arrows & Yellow 2F Backspace/Delete, skips Enter/Esc/Red");
    }

    // 7. Joystick hint hysteresis
    {
        Check(!UpdateJoystickHintState(false, 0.0f, 18.0f, 8.0f) &&
              !UpdateJoystickHintState(false, 12.0f, 18.0f, 8.0f) &&
              !UpdateJoystickHintState(false, -12.0f, 18.0f, 8.0f) &&
              UpdateJoystickHintState(false, 18.0f, 18.0f, 8.0f) &&
              UpdateJoystickHintState(false, -18.0f, 18.0f, 8.0f) &&
              UpdateJoystickHintState(true, 12.0f, 18.0f, 8.0f) &&
              UpdateJoystickHintState(true, -12.0f, 18.0f, 8.0f) &&
              !UpdateJoystickHintState(true, 6.0f, 18.0f, 8.0f) &&
              !UpdateJoystickHintState(true, -6.0f, 18.0f, 8.0f),
              "UpdateJoystickHintState applies clean left/right hysteresis");
    }
}

void TestNativeShortcutClassification() {
    // Non-elevated: shell shortcuts route to native Win32/COM APIs
    Check(ClassifyNativeShortcut({false, false, false, true, 'D'}, false) == NativeShortcutKind::ToggleDesktop,
          "Non-elevated Win+D -> ToggleDesktop");
    Check(ClassifyNativeShortcut({false, false, false, true, VK_TAB}, false) == NativeShortcutKind::TaskView,
          "Non-elevated Win+Tab -> TaskView");
    Check(ClassifyNativeShortcut({false, false, true, true, 'S'}, false) == NativeShortcutKind::ScreenClip,
          "Non-elevated Win+Shift+S -> ScreenClip");
    Check(ClassifyNativeShortcut({false, false, false, true, 'L'}, false) == NativeShortcutKind::LockScreen,
          "Non-elevated Win+L -> LockScreen");
    Check(ClassifyNativeShortcut({false, true, false, false, VK_TAB}, false) == NativeShortcutKind::SwitchWindowNext,
          "Non-elevated Alt+Tab -> SwitchWindowNext");
    Check(ClassifyNativeShortcut({false, true, true, false, VK_TAB}, false) == NativeShortcutKind::SwitchWindowPrev,
          "Non-elevated Alt+Shift+Tab -> SwitchWindowPrev");
    Check(ClassifyNativeShortcut({false, true, false, false, VK_F4}, false) == NativeShortcutKind::CloseForeground,
          "Non-elevated Alt+F4 -> CloseForeground");

    // Elevated: Win+D stays deterministic Win32 ToggleDesktop; Win+Tab/Shift+S switch to high-integrity SendInput
    Check(ClassifyNativeShortcut({false, false, false, true, 'D'}, true) == NativeShortcutKind::ToggleDesktop,
          "Elevated Win+D -> ToggleDesktop");
    Check(ClassifyNativeShortcut({false, false, false, true, VK_TAB}, true) == NativeShortcutKind::None,
          "Elevated Win+Tab -> SendInput path");
    Check(ClassifyNativeShortcut({false, false, true, true, 'S'}, true) == NativeShortcutKind::None,
          "Elevated Win+Shift+S -> SendInput path");
    // Always-native Win32 APIs stay native even when elevated
    Check(ClassifyNativeShortcut({false, false, false, true, 'L'}, true) == NativeShortcutKind::LockScreen,
          "Elevated Win+L -> LockScreen");
    Check(ClassifyNativeShortcut({false, true, false, false, VK_TAB}, true) == NativeShortcutKind::SwitchWindowNext,
          "Elevated Alt+Tab -> SwitchWindowNext");
    Check(ClassifyNativeShortcut({false, true, true, false, VK_TAB}, true) == NativeShortcutKind::SwitchWindowPrev,
          "Elevated Alt+Shift+Tab -> SwitchWindowPrev");
    Check(ClassifyNativeShortcut({false, true, false, false, VK_F4}, true) == NativeShortcutKind::CloseForeground,
          "Elevated Alt+F4 -> CloseForeground");

    Check(ClassifyNativeShortcut({true, false, false, false, 'C'}, false) == NativeShortcutKind::None,
          "App Ctrl+C -> SendInput path");
    Check(ClassifyNativeShortcut({true, false, false, false, 'W'}, false) == NativeShortcutKind::None,
          "App Ctrl+W -> SendInput path");
    Check(ClassifyNativeShortcut({true, true, true, false, 'Q'}, false) == NativeShortcutKind::None,
          "App Ctrl+Alt+Shift+Q -> SendInput path");
    Check(ClassifyNativeShortcut({false, false, false, false, VK_BROWSER_BACK}, false) == NativeShortcutKind::None,
          "App BrowserBack -> SendInput path");
    Check(ClassifyNativeShortcut({false, false, false, true, 0}, false) == NativeShortcutKind::None,
          "Win(vk=0) -> SendInput path");
}

void TestVirtualTouchpadWindowMatching() {
    // 1. Simplified Chinese Windows (zh-CN) ShellExperienceHost inside ApplicationFrameWindow
    {
        VirtualTouchpadWindowInfo info;
        info.topClass = L"ApplicationFrameWindow";
        info.topTitle = L"";
        info.topExeLower = L"applicationframehost.exe";
        info.childClass = L"Windows.UI.Core.CoreWindow";
        info.childTitle = L"Windows Shell Experience 主机";
        info.childExeLower = L"shellexperiencehost.exe";
        Check(ScoreVirtualTouchpadWindow(info) >= 2,
              "zh-CN ShellExperienceHost CoreWindow in ApplicationFrameWindow matches");
    }

    // 2. English Windows (en-US)
    {
        VirtualTouchpadWindowInfo info;
        info.topClass = L"ApplicationFrameWindow";
        info.topTitle = L"";
        info.topExeLower = L"applicationframehost.exe";
        info.childClass = L"Windows.UI.Core.CoreWindow";
        info.childTitle = L"Windows Shell Experience Host";
        info.childExeLower = L"shellexperiencehost.exe";
        Check(ScoreVirtualTouchpadWindow(info) >= 2,
              "en-US ShellExperienceHost CoreWindow in ApplicationFrameWindow matches");
    }

    // 3. Japanese / empty-title Windows
    {
        VirtualTouchpadWindowInfo ja;
        ja.topClass = L"ApplicationFrameWindow";
        ja.topExeLower = L"applicationframehost.exe";
        ja.childClass = L"Windows.UI.Core.CoreWindow";
        ja.childTitle = L"Windows シェル エクスペリエンス ホスト";
        ja.childExeLower = L"shellexperiencehost.exe";

        VirtualTouchpadWindowInfo emptyTitle = ja;
        emptyTitle.childTitle = L"";

        Check(ScoreVirtualTouchpadWindow(ja) >= 2 && ScoreVirtualTouchpadWindow(emptyTitle) >= 2,
              "Japanese and empty-title ShellExperienceHost CoreWindow match generically");
    }

    // 4. Priority ordering: explicit touchpad title (4) > topmost (3) > plain structural (2)
    {
        VirtualTouchpadWindowInfo plain;
        plain.topClass = L"ApplicationFrameWindow";
        plain.topExeLower = L"applicationframehost.exe";
        plain.childClass = L"Windows.UI.Core.CoreWindow";
        plain.childTitle = L"Windows Shell Experience 主机";
        plain.childExeLower = L"shellexperiencehost.exe";

        VirtualTouchpadWindowInfo topMost = plain;
        topMost.topIsTopMost = true;

        VirtualTouchpadWindowInfo explicitTitle = topMost;
        explicitTitle.topTitle = L"虚拟触摸板";

        const int sPlain = ScoreVirtualTouchpadWindow(plain);
        const int sTop = ScoreVirtualTouchpadWindow(topMost);
        const int sExplicit = ScoreVirtualTouchpadWindow(explicitTitle);
        Check(sExplicit > sTop && sTop > sPlain && sPlain == 2 && sTop == 3 && sExplicit == 4,
              "Touchpad match score ordering is explicit(4) > topmost(3) > structural(2)");
    }

    // 5. Regular UWP apps must NEVER match
    {
        VirtualTouchpadWindowInfo calc;
        calc.topClass = L"ApplicationFrameWindow";
        calc.topTitle = L"计算器";
        calc.topExeLower = L"applicationframehost.exe";
        calc.childClass = L"Windows.UI.Core.CoreWindow";
        calc.childTitle = L"计算器";
        calc.childExeLower = L"calculatorapp.exe";

        VirtualTouchpadWindowInfo settings;
        settings.topClass = L"ApplicationFrameWindow";
        settings.topTitle = L"设置";
        settings.topExeLower = L"applicationframehost.exe";
        settings.childClass = L"Windows.UI.Core.CoreWindow";
        settings.childTitle = L"设置";
        settings.childExeLower = L"systemsettings.exe";

        Check(ScoreVirtualTouchpadWindow(calc) == 0 && ScoreVirtualTouchpadWindow(settings) == 0,
              "Regular UWP apps (Calculator, Settings) score 0");
    }

    // 6. Top-level ShellExperienceHost flyouts (without touchpad title) must NEVER match
    {
        VirtualTouchpadWindowInfo emptyFlyout;
        emptyFlyout.topClass = L"Windows.UI.Core.CoreWindow";
        emptyFlyout.topTitle = L"";
        emptyFlyout.topExeLower = L"shellexperiencehost.exe";

        VirtualTouchpadWindowInfo quickSettings;
        quickSettings.topClass = L"Windows.UI.Core.CoreWindow";
        quickSettings.topTitle = L"Quick settings";
        quickSettings.topExeLower = L"shellexperiencehost.exe";

        Check(ScoreVirtualTouchpadWindow(emptyFlyout) == 0 && ScoreVirtualTouchpadWindow(quickSettings) == 0,
              "Top-level ShellExperienceHost flyouts without touchpad title score 0");
    }

    // 7. Fallback top-level shellexperiencehost / textinputhost with explicit virtual touchpad title
    {
        VirtualTouchpadWindowInfo enTop;
        enTop.topClass = L"Windows.UI.Core.CoreWindow";
        enTop.topTitle = L"Virtual Touchpad";
        enTop.topExeLower = L"shellexperiencehost.exe";

        VirtualTouchpadWindowInfo zhTop;
        zhTop.topClass = L"Windows.UI.Core.CoreWindow";
        zhTop.topTitle = L"虚拟触摸板";
        zhTop.topExeLower = L"textinputhost.exe";

        Check(ScoreVirtualTouchpadWindow(enTop) == 1 && ScoreVirtualTouchpadWindow(zhTop) == 1,
              "Top-level ShellExperienceHost/TextInputHost with explicit Virtual Touchpad title scores 1");
    }
}

} // namespace

void TestNewShapesAndFullCrossConfusion() {
    auto scoreAgainst = [](const std::vector<Point2D>& drawn, BuiltinShapeType shape, bool rev) {
        const auto norm = NormalizeTemplate(drawn);
        const float aspect = ComputeAspectRatio(drawn);
        float best = 0.0f;
        for (const auto& tpl : GetBuiltinShapeVariants(shape, rev)) {
            const float sc = MatchShapeScore(norm, tpl, true, aspect);
            if (sc > best) best = sc;
        }
        return best;
    };

    // 1. IsBuiltinShapeReversible breakdown (7 reversible, 4 non-reversible).
    int revCount = 0;
    int nonRevCount = 0;
    for (int i = 0; i < kBuiltinShapeCount; ++i) {
        if (IsBuiltinShapeReversible(static_cast<BuiltinShapeType>(i))) ++revCount;
        else ++nonRevCount;
    }
    Check(kBuiltinShapeCount == 11 && revCount == 7 && nonRevCount == 4,
          "IsBuiltinShapeReversible returns 7 reversible and 4 non-reversible shapes",
          "total=" + std::to_string(kBuiltinShapeCount) + " rev=" + std::to_string(revCount));

    // 2. All 4 new shapes recognize cleanly with jitter and tilt.
    const BuiltinShapeType newShapes[] = {
        BuiltinShapeType::ChevronRight,
        BuiltinShapeType::ChevronLeft,
        BuiltinShapeType::Caret,
        BuiltinShapeType::ShapeM
    };
    const char* newNames[] = {
        "ChevronRight", "ChevronLeft", "Caret", "ShapeM"
    };
    bool newOk = true;
    std::string newFail;
    for (size_t i = 0; i < 4; ++i) {
        const auto drawn = TransformStroke(GetBuiltinShapeRaw(newShapes[i], false),
                                           0.34f, (i % 2 == 0) ? 10.0f : -10.0f, 0.75f, 0.5f, 0.003f);
        const float sc = scoreAgainst(drawn, newShapes[i], false);
        if (sc < 0.72f) {
            newOk = false;
            newFail += std::string(newNames[i]) + "=" + std::to_string(sc) + "; ";
        }
    }
    Check(newOk, "All 4 new built-in shapes match cleanly with jitter and tilt (>=0.72)", newFail);

    // 3. Full 18x18 cross-confusion matrix across 11 forward + 7 reversible shapes.
    struct Entry {
        BuiltinShapeType shape;
        bool reversed;
        const char* name;
    };
    const std::vector<Entry> allEntries = {
        {BuiltinShapeType::ShapeS, false, "S"},
        {BuiltinShapeType::ShapeZ, false, "Z"},
        {BuiltinShapeType::ShapeL, false, "L"},
        {BuiltinShapeType::ShapeO, false, "O"},
        {BuiltinShapeType::ShapeV, false, "V"},
        {BuiltinShapeType::ShapeC, false, "C"},
        {BuiltinShapeType::ShapeW, false, "W"},
        {BuiltinShapeType::ChevronRight, false, "ChevronRight"},
        {BuiltinShapeType::ChevronLeft, false, "ChevronLeft"},
        {BuiltinShapeType::Caret, false, "Caret"},
        {BuiltinShapeType::ShapeM, false, "M"},
        {BuiltinShapeType::ShapeS, true, "revS"},
        {BuiltinShapeType::ShapeZ, true, "revZ"},
        {BuiltinShapeType::ShapeL, true, "revL"},
        {BuiltinShapeType::ShapeV, true, "revV"},
        {BuiltinShapeType::ShapeC, true, "revC"},
        {BuiltinShapeType::ShapeW, true, "revW"},
        {BuiltinShapeType::ShapeM, true, "revM"},
    };
    bool matrixOk = true;
    std::string worst;
    for (size_t i = 0; i < allEntries.size(); ++i) {
        const auto drawn = TransformStroke(
            GetBuiltinShapeRaw(allEntries[i].shape, allEntries[i].reversed),
            0.35f, (i % 2 == 0) ? 10.0f : -10.0f, 0.8f, 0.5f, 0.002f);
        const float selfScore = scoreAgainst(drawn, allEntries[i].shape, allEntries[i].reversed);
        if (selfScore < 0.80f) {
            matrixOk = false;
            worst += std::string(allEntries[i].name) + " self=" + std::to_string(selfScore) + "; ";
        }
        for (size_t j = 0; j < allEntries.size(); ++j) {
            if (i == j) continue;
            const float off = scoreAgainst(drawn, allEntries[j].shape, allEntries[j].reversed);
            if (off >= 0.75f) {
                matrixOk = false;
                worst += std::string(allEntries[i].name) + "->" + allEntries[j].name + "=" + std::to_string(off) + "; ";
            }
        }
    }
    Check(allEntries.size() == 18 && matrixOk,
          "18x18 forward+reverse built-in shape cross-confusion (<0.75)", worst);

    // 4. Straight swipes never match the 4 new shapes.
    const std::vector<Point2D> straightRight = {{0.2f, 0.5f}, {0.35f, 0.5f}, {0.5f, 0.5f}, {0.65f, 0.5f}};
    const std::vector<Point2D> straightLeft  = {{0.65f, 0.5f}, {0.5f, 0.5f}, {0.35f, 0.5f}, {0.2f, 0.5f}};
    const std::vector<Point2D> straightUp    = {{0.5f, 0.7f}, {0.5f, 0.55f}, {0.5f, 0.4f}, {0.5f, 0.25f}};
    const std::vector<Point2D> straightDown  = {{0.5f, 0.25f}, {0.5f, 0.4f}, {0.5f, 0.55f}, {0.5f, 0.7f}};
    const std::vector<Point2D>* straights[] = {&straightRight, &straightLeft, &straightUp, &straightDown};
    const BuiltinShapeType guarded[] = {
        BuiltinShapeType::ChevronRight, BuiltinShapeType::ChevronLeft,
        BuiltinShapeType::Caret, BuiltinShapeType::ShapeM
    };
    bool straightRejected = true;
    for (const auto* s : straights) {
        for (BuiltinShapeType g : guarded) {
            if (scoreAgainst(*s, g, false) >= 0.72f) {
                straightRejected = false;
            }
        }
    }
    Check(straightRejected, "Straight swipes reject ChevronRight, ChevronLeft, Caret, and ShapeM");

    // 5. ChevronRight (>), ChevronLeft (<), and Caret (^) never engage ContinuousArrowController.
    {
        bool engaged = false;
        const auto cr = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ChevronRight, false), 0.24f, 0.0f, 0.6f, 0.5f);
        ContinuousArrowController ctl1;
        for (size_t i = 0; i < cr.size(); ++i) {
            if (ctl1.OnPoint(cr[i], 100 + static_cast<uint64_t>(i) * 14).engaged) engaged = true;
        }
        const auto cl = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::ChevronLeft, false), 0.24f, 0.0f, 0.6f, 0.5f);
        ContinuousArrowController ctl2;
        for (size_t i = 0; i < cl.size(); ++i) {
            if (ctl2.OnPoint(cl[i], 100 + static_cast<uint64_t>(i) * 14).engaged) engaged = true;
        }
        const auto caret = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::Caret, false), 0.26f, 0.0f, 0.6f, 0.5f);
        ContinuousArrowController ctl3;
        for (size_t i = 0; i < caret.size(); ++i) {
            if (ctl3.OnPoint(caret[i], 100 + static_cast<uint64_t>(i) * 14).engaged) engaged = true;
        }
        Check(!engaged, "ChevronRight, ChevronLeft, and Caret never engage continuous arrow mode");
    }

    // 6. Display name for Caret is "画 ^", and wide/handwritten '^' beats Direction Right/Up on Green channel.
    {
        Check(BuiltinShapeDisplayName(BuiltinShapeType::Caret, false) == L"画 ^",
              "Caret display name is '画 ^'");

        AppConfig cfg;
        const auto& catalog = GetCommonPresetCatalog();
        std::vector<size_t> allIdx(catalog.size());
        for (size_t i = 0; i < catalog.size(); ++i) allIdx[i] = i;
        size_t skipped = 0;
        AddSelectedPresets(cfg, allIdx, skipped);

        // Wide/flat handwritten '^' (height = 0.40 * width) that previously triggered Direction::Right!
        const std::vector<Point2D> flatCaret = {
            {0.40f, 0.55f}, {0.46f, 0.49f}, {0.52f, 0.43f}, {0.58f, 0.49f}, {0.64f, 0.55f}
        };
        CompletedStroke cs;
        cs.fingerCount = 1;
        cs.triggerChannel = TriggerChannel::Green;
        cs.points = flatCaret;
        const auto resFlat = EvaluateCompletedStroke(cs, L"notepad.exe", cfg.rules, 0.72f);

        // Standard handwritten '^'
        cs.points = TransformStroke(GetBuiltinShapeRaw(BuiltinShapeType::Caret, false), 0.28f, -6.0f, 0.6f, 0.5f, 0.003f);
        const auto resStd = EvaluateCompletedStroke(cs, L"notepad.exe", cfg.rules, 0.72f);

        const bool flatOk = resFlat.matched && resFlat.ruleIndex >= 0 &&
                            cfg.rules[static_cast<size_t>(resFlat.ruleIndex)].kind == GestureKind::BuiltinShape &&
                            cfg.rules[static_cast<size_t>(resFlat.ruleIndex)].builtinShape == BuiltinShapeType::Caret;
        const bool stdOk = resStd.matched && resStd.ruleIndex >= 0 &&
                           cfg.rules[static_cast<size_t>(resStd.ruleIndex)].kind == GestureKind::BuiltinShape &&
                           cfg.rules[static_cast<size_t>(resStd.ruleIndex)].builtinShape == BuiltinShapeType::Caret;
        Check(flatOk && stdOk, "Wide and standard handwritten '^' match Caret instead of Direction swipe",
              "flat=" + std::to_string(resFlat.score) + " std=" + std::to_string(resStd.score));
    }
}

void TestDiagonalDirectionsAndChannelTwoFinger() {
    auto makeRay = [](float deg, float len = 0.25f) {
        constexpr float kPi = 3.14159265358979323846f;
        const float rad = deg * kPi / 180.0f;
        const float dx = std::cos(rad) * len;
        const float dy = std::sin(rad) * len;
        std::vector<Point2D> pts;
        for (int i = 0; i <= 10; ++i) {
            const float f = static_cast<float>(i) / 10.0f;
            pts.push_back({0.5f + dx * f, 0.5f + dy * f});
        }
        return pts;
    };

    // 1. All 8 directions classify cleanly, and the 4-degree buffer deadzone (26 deg) rejects cleanly.
    struct DirCase {
        float deg;
        DirectionType expected;
    };
    const DirCase cases[] = {
        {0.0f, DirectionType::Right},
        {20.0f, DirectionType::Right},
        {45.0f, DirectionType::DownRight},
        {90.0f, DirectionType::Down},
        {135.0f, DirectionType::DownLeft},
        {180.0f, DirectionType::Left},
        {-135.0f, DirectionType::UpLeft},
        {-90.0f, DirectionType::Up},
        {-45.0f, DirectionType::UpRight},
    };
    bool all8Ok = true;
    for (const auto& c : cases) {
        DirectionType out = DirectionType::Up;
        float str = 0.0f, net = 0.0f;
        if (!ClassifyDirection(makeRay(c.deg), out, str, net) || out != c.expected) {
            all8Ok = false;
        }
    }
    DirectionType deadOut = DirectionType::Up;
    float deadStr = 0.0f, deadNet = 0.0f;
    const bool deadzoneRejected = !ClassifyDirection(makeRay(26.0f), deadOut, deadStr, deadNet);
    Check(all8Ok && deadzoneRejected, "8-direction classification and 26-deg deadzone buffer work cleanly");

    // 2. Full 39-rule preset catalog: Green 1F DownLeft=Undo, UpRight=Redo; Green 2F=Shift+Arrows;
    //    Yellow 2F=Backspace/Delete/Enter/Esc; Red 2F Down=LockScreen.
    AppConfig cfg;
    const auto& catalog = GetCommonPresetCatalog();
    std::vector<size_t> allIdx(catalog.size());
    for (size_t i = 0; i < catalog.size(); ++i) allIdx[i] = i;
    size_t skipped = 0;
    AddSelectedPresets(cfg, allIdx, skipped);

    auto evalRay = [&](TriggerChannel ch, int fingers, float deg) {
        CompletedStroke cs;
        cs.triggerChannel = ch;
        cs.fingerCount = fingers;
        cs.points = makeRay(deg);
        return EvaluateCompletedStroke(cs, L"notepad.exe", cfg.rules, 0.72f);
    };

    const auto rUndo = evalRay(TriggerChannel::Green, 1, 135.0f);
    const auto rRedo = evalRay(TriggerChannel::Green, 1, -45.0f);
    const auto rSelRight = evalRay(TriggerChannel::Green, 2, 0.0f);
    const auto rBack = evalRay(TriggerChannel::Yellow, 2, 180.0f);
    const auto rDel = evalRay(TriggerChannel::Yellow, 2, 0.0f);
    const auto rEnter = evalRay(TriggerChannel::Yellow, 2, -90.0f);
    const auto rEsc = evalRay(TriggerChannel::Yellow, 2, 90.0f);
    const auto rLock = evalRay(TriggerChannel::Red, 2, 90.0f);

    Check(rUndo.matched && cfg.rules[static_cast<size_t>(rUndo.ruleIndex)].hotkey.vk == 'Z' &&
          rRedo.matched && cfg.rules[static_cast<size_t>(rRedo.ruleIndex)].hotkey.vk == 'Y' &&
          rSelRight.matched && cfg.rules[static_cast<size_t>(rSelRight.ruleIndex)].hotkey.shift &&
          cfg.rules[static_cast<size_t>(rSelRight.ruleIndex)].hotkey.vk == VK_RIGHT,
          "Green 1F DownLeft/UpRight match Undo/Redo and Green 2F Right matches Shift+Right");

    Check(rBack.matched && cfg.rules[static_cast<size_t>(rBack.ruleIndex)].hotkey.vk == VK_BACK &&
          rDel.matched && cfg.rules[static_cast<size_t>(rDel.ruleIndex)].hotkey.vk == VK_DELETE &&
          rEnter.matched && cfg.rules[static_cast<size_t>(rEnter.ruleIndex)].hotkey.vk == VK_RETURN &&
          rEsc.matched && cfg.rules[static_cast<size_t>(rEsc.ruleIndex)].hotkey.vk == VK_ESCAPE &&
          rLock.matched && cfg.rules[static_cast<size_t>(rLock.ruleIndex)].hotkey.win &&
          cfg.rules[static_cast<size_t>(rLock.ruleIndex)].hotkey.vk == 'L',
          "Yellow 2F matches Backspace/Delete/Enter/Esc and Red 2F Down matches Win+L");

    // 3. Diagonal long swipe (45 deg) never engages ContinuousArrowController.
    {
        ContinuousArrowController ctl;
        bool engaged = false;
        const auto diag = makeRay(135.0f, 0.36f);
        for (size_t i = 0; i < diag.size(); ++i) {
            if (ctl.OnPoint(diag[i], 100 + static_cast<uint64_t>(i) * 25).engaged) engaged = true;
        }
        Check(!engaged, "Diagonal Undo/Redo swipe never engages continuous arrow mode");
    }

    // 4. Yellow 2F single-direction repeat: Left (Backspace) repeats only Left even if finger jitters right/up,
    //    and dragging Up (Enter) NEVER engages continuous mode.
    {
        const auto masks = CollectContinuousDirectionMasks(cfg.rules, TriggerChannel::Yellow, 2, L"notepad.exe");
        ContinuousArrowController ctlUp;
        bool upEngaged = false;
        for (int i = 0; i <= 30; ++i) {
            const auto ev = ctlUp.OnPoint({0.5f, 0.7f - 0.01f * static_cast<float>(i)},
                                          100 + static_cast<uint64_t>(i) * 16,
                                          masks.allowedMask, masks.singleDirOnlyMask);
            if (ev.engaged || ev.fireNow) upEngaged = true;
        }

        ContinuousArrowController ctlLeft;
        int leftFires = 0;
        bool anyNonLeftFire = false;
        uint64_t t = 100;
        for (int i = 0; i <= 30; ++i) {
            const auto ev = ctlLeft.OnPoint({0.80f - 0.01f * static_cast<float>(i), 0.50f},
                                            t, masks.allowedMask, masks.singleDirOnlyMask);
            t += 16;
            if (ev.fireNow) {
                if (ev.direction == DirectionType::Left) ++leftFires;
                else anyNonLeftFire = true;
            }
        }
        // Pull back right and jitter up/down after engaging Left: must NOT fire Right/Up/Down!
        for (int i = 1; i <= 15; ++i) {
            const auto ev = ctlLeft.OnPoint({0.50f + 0.01f * static_cast<float>(i), 0.50f - 0.008f * static_cast<float>(i)},
                                            t, masks.allowedMask, masks.singleDirOnlyMask);
            t += 16;
            if (ev.fireNow && ev.direction != DirectionType::Left) {
                anyNonLeftFire = true;
            }
        }
        // Hold still -> should continue repeating Left (Backspace).
        const auto holdEv = ctlLeft.OnTick(t + 300, masks.allowedMask, masks.singleDirOnlyMask);
        if (holdEv.fireNow && holdEv.direction == DirectionType::Left) ++leftFires;
        if (holdEv.fireNow && holdEv.direction != DirectionType::Left) anyNonLeftFire = true;

        Check(!upEngaged && ctlLeft.IsEngaged() && leftFires >= 4 && !anyNonLeftFire,
              "Yellow 2F Left repeats Backspace single-direction only, and Up (Enter) never enters repeat mode",
              "leftFires=" + std::to_string(leftFires));
    }
}

void TestTapDoubleTapAndMouseActions() {
    // 1. Channel 1-finger tap emits isTap=true.
    {
        MultiTouchStrokeTracker tr;
        tr.SetAllowSingleFingerAnywhere(true);
        CompletedStroke cs;
        TouchFrame f1{100, 16.0f / 9.0f, {{1, 0.70f, 0.45f}}};
        TouchFrame f2{135, 16.0f / 9.0f, {{1, 0.703f, 0.452f}}};
        TouchFrame up{150, 16.0f / 9.0f, {}};
        tr.PushFrame(f1, cs);
        tr.PushFrame(f2, cs);
        const bool emitted = tr.PushFrame(up, cs);
        Check(emitted && cs.isTap && cs.tapCount == 1 && cs.fingerCount == 1 && !cs.points.empty(),
              "Channel 1-finger quick tap emits isTap=true");
    }

    // 2. 2-finger quick tap emits isTap=true, while 2-finger pinch-to-zoom is rejected as NOT a tap.
    {
        MultiTouchStrokeTracker trTap;
        CompletedStroke csTap;
        TouchFrame t1{100, 16.0f / 9.0f, {{1, 0.60f, 0.50f}, {2, 0.70f, 0.50f}}};
        TouchFrame t2{140, 16.0f / 9.0f, {{1, 0.602f, 0.501f}, {2, 0.701f, 0.499f}}};
        TouchFrame tUp{160, 16.0f / 9.0f, {}};
        trTap.PushFrame(t1, csTap);
        trTap.PushFrame(t2, csTap);
        const bool tapEmitted = trTap.PushFrame(tUp, csTap);

        MultiTouchStrokeTracker trPinch;
        CompletedStroke csPinch;
        TouchFrame p1{100, 16.0f / 9.0f, {{1, 0.60f, 0.50f}, {2, 0.70f, 0.50f}}};
        TouchFrame p2{140, 16.0f / 9.0f, {{1, 0.52f, 0.50f}, {2, 0.78f, 0.50f}}};
        TouchFrame pUp{170, 16.0f / 9.0f, {}};
        trPinch.PushFrame(p1, csPinch);
        trPinch.PushFrame(p2, csPinch);
        const bool pinchEmitted = trPinch.PushFrame(pUp, csPinch);

        Check(tapEmitted && csTap.isTap && csTap.fingerCount == 2 && !pinchEmitted,
              "2-finger tap emits isTap=true while stationary-centroid pinch-to-zoom is rejected");
    }

    // 3. TapDisambiguator: immediate single tap, double tap combine, distance rejection, timeout flush.
    {
        TapDisambiguator dis;
        CompletedStroke tap1;
        tap1.triggerChannel = TriggerChannel::Yellow;
        tap1.fingerCount = 1;
        tap1.isTap = true;
        tap1.tapCount = 1;
        tap1.points = {{0.60f, 0.40f}};

        // No DoubleTap rule -> immediate fire
        const auto imm = dis.SubmitTap(tap1, 1000, false);
        Check(imm.size() == 1 && imm[0].tapCount == 1 && !dis.HasPending(),
              "TapDisambiguator fires single tap immediately when no DoubleTap rule exists");

        // DoubleTap rule exists -> buffer 1st tap, merge 2nd close tap into DoubleTap
        const auto buf1 = dis.SubmitTap(tap1, 2000, true);
        CompletedStroke tap2 = tap1;
        tap2.points = {{0.61f, 0.41f}};
        const auto merged = dis.SubmitTap(tap2, 2150, true);
        Check(buf1.empty() && merged.size() == 1 && merged[0].tapCount == 2 && !dis.HasPending(),
              "TapDisambiguator combines two nearby taps within 280ms into DoubleTap");

        // Single tap timeout flushes cleanly
        dis.SubmitTap(tap1, 3000, true);
        CompletedStroke timedOut;
        const bool notYet = dis.PollTimeout(3200, timedOut);
        const bool flushed = dis.PollTimeout(3280, timedOut);
        Check(!notYet && flushed && timedOut.tapCount == 1 && !dis.HasPending(),
              "TapDisambiguator flushes pending single tap after 280ms window");
    }

    // 4. EvaluateCompletedStroke matches Tap vs DoubleTap + JSON round-trip preserves new enums.
    {
        GestureRule rTap;
        rTap.id = 1;
        rTap.name = L"左键单击";
        rTap.enabled = true;
        rTap.triggerChannel = TriggerChannel::Yellow;
        rTap.fingerCount = 1;
        rTap.kind = GestureKind::Tap;
        rTap.actionType = ActionType::MouseLeftClick;

        GestureRule rDbl;
        rDbl.id = 2;
        rDbl.name = L"左键双击";
        rDbl.enabled = true;
        rDbl.triggerChannel = TriggerChannel::Yellow;
        rDbl.fingerCount = 1;
        rDbl.kind = GestureKind::DoubleTap;
        rDbl.actionType = ActionType::MouseLeftDoubleClick;

        GestureRule rRight;
        rRight.id = 3;
        rRight.name = L"右键单击";
        rRight.enabled = true;
        rRight.triggerChannel = TriggerChannel::Yellow;
        rRight.fingerCount = 2;
        rRight.kind = GestureKind::Tap;
        rRight.actionType = ActionType::MouseRightClick;

        CompletedStroke s1;
        s1.triggerChannel = TriggerChannel::Yellow;
        s1.fingerCount = 1;
        s1.isTap = true;
        s1.tapCount = 1;
        s1.points = {{0.5f, 0.5f}};
        const auto res1 = EvaluateCompletedStroke(s1, L"explorer.exe", {rTap, rDbl, rRight}, 0.72f);

        CompletedStroke s2 = s1;
        s2.tapCount = 2;
        const auto res2 = EvaluateCompletedStroke(s2, L"explorer.exe", {rTap, rDbl, rRight}, 0.72f);

        CompletedStroke s3 = s1;
        s3.fingerCount = 2;
        const auto res3 = EvaluateCompletedStroke(s3, L"explorer.exe", {rTap, rDbl, rRight}, 0.72f);

        Check(res1.matched && res1.ruleIndex == 0 &&
              res2.matched && res2.ruleIndex == 1 &&
              res3.matched && res3.ruleIndex == 2,
              "EvaluateCompletedStroke matches 1F Tap, 1F DoubleTap, and 2F Tap accurately");

        AppConfig cfg;
        cfg.rules = {rTap, rDbl, rRight};
        GestureRule diagRule;
        diagRule.id = 4;
        diagRule.name = L"撤销斜滑";
        diagRule.triggerChannel = TriggerChannel::Green;
        diagRule.fingerCount = 1;
        diagRule.kind = GestureKind::Direction;
        diagRule.direction = DirectionType::DownLeft;
        diagRule.actionType = ActionType::MouseRightDoubleClick;
        cfg.rules.push_back(diagRule);

        AppConfig loaded;
        std::wstring err;
        const bool ok = DeserializeConfigJson(SerializeConfigJson(cfg), loaded, err);
        Check(ok && loaded.rules.size() == 4 &&
              loaded.rules[0].kind == GestureKind::Tap && loaded.rules[0].actionType == ActionType::MouseLeftClick &&
              loaded.rules[1].kind == GestureKind::DoubleTap && loaded.rules[1].actionType == ActionType::MouseLeftDoubleClick &&
              loaded.rules[2].actionType == ActionType::MouseRightClick &&
              loaded.rules[3].direction == DirectionType::DownLeft && loaded.rules[3].actionType == ActionType::MouseRightDoubleClick,
              "Config JSON round-trip preserves Tap, DoubleTap, diagonal directions, and Mouse click actions");
    }
}

void TestMouseScrollActionsAndContinuousScroll() {
    // 1. Verify natural-touch wheel delta sign & axis mapping for all 4 scroll actions.
    const auto sd1 = GetMouseScrollSpec(ActionType::MouseScrollDown, 1);
    const auto sd3 = GetMouseScrollSpec(ActionType::MouseScrollDown, 3);
    const auto su1 = GetMouseScrollSpec(ActionType::MouseScrollUp, 1);
    const auto sr1 = GetMouseScrollSpec(ActionType::MouseScrollRight, 1);
    const auto sl1 = GetMouseScrollSpec(ActionType::MouseScrollLeft, 1);
    Check(sd1.valid && !sd1.horizontal && sd1.delta == -WHEEL_DELTA &&
          sd3.valid && !sd3.horizontal && sd3.delta == -WHEEL_DELTA * 3 &&
          su1.valid && !su1.horizontal && su1.delta == WHEEL_DELTA &&
          sr1.valid && sr1.horizontal && sr1.delta == WHEEL_DELTA &&
          sl1.valid && sl1.horizontal && sl1.delta == -WHEEL_DELTA &&
          !GetMouseScrollSpec(ActionType::Hotkey, 1).valid,
          "GetMouseScrollSpec maps natural scroll directions to correct axes and signed deltas");

    // 2. Vertical-only scroll rules are recognized as continuous and ignore horizontal jitter.
    GestureRule upScroll;
    upScroll.id = 1;
    upScroll.name = L"向下滚动";
    upScroll.enabled = true;
    upScroll.triggerChannel = TriggerChannel::Yellow;
    upScroll.fingerCount = 1;
    upScroll.kind = GestureKind::Direction;
    upScroll.direction = DirectionType::Up; // natural: swipe up scrolls down
    upScroll.actionType = ActionType::MouseScrollDown;

    GestureRule downScroll = upScroll;
    downScroll.id = 2;
    downScroll.name = L"向上滚动";
    downScroll.direction = DirectionType::Down; // natural: swipe down scrolls up
    downScroll.actionType = ActionType::MouseScrollUp;

    GestureRule rightScroll = upScroll;
    rightScroll.id = 3;
    rightScroll.name = L"向右滚动";
    rightScroll.direction = DirectionType::Left; // natural: swipe left scrolls right
    rightScroll.actionType = ActionType::MouseScrollRight;

    GestureRule leftScroll = upScroll;
    leftScroll.id = 4;
    leftScroll.name = L"向左滚动";
    leftScroll.direction = DirectionType::Right; // natural: swipe right scrolls left
    leftScroll.actionType = ActionType::MouseScrollLeft;

    const std::vector<GestureRule> vertRules = {upScroll, downScroll};
    const auto masks = CollectContinuousDirectionMasks(vertRules, TriggerChannel::Yellow, 1, L"chrome.exe");
    Check(IsMouseScrollDirectionRule(upScroll) &&
          IsContinuousDirectionRule(upScroll) &&
          masks.allowedMask == ((1u << static_cast<int>(DirectionType::Up)) |
                                (1u << static_cast<int>(DirectionType::Down))) &&
          masks.singleDirOnlyMask == 0,
          "CollectContinuousDirectionMasks enables vertical-only continuous scroll rules");

    // Swipe up (scroll down), jitter horizontally, then reverse down (scroll up).
    ContinuousArrowController ctl;
    int upFires = 0;
    int downFires = 0;
    bool anyHorz = false;
    uint64_t t = 100;
    for (int i = 0; i <= 30; ++i) {
        const auto ev = ctl.OnPoint({0.50f, 0.78f - 0.01f * static_cast<float>(i)},
                                    t, masks.allowedMask, masks.singleDirOnlyMask);
        t += 16;
        if (ev.fireNow) {
            if (ev.direction == DirectionType::Up) ++upFires;
            else if (ev.direction == DirectionType::Down) ++downFires;
            else anyHorz = true;
        }
    }
    // Strong horizontal drift while keeping Y steady must NOT emit Left/Right.
    for (int i = 1; i <= 10; ++i) {
        const auto ev = ctl.OnPoint({0.50f + 0.015f * static_cast<float>(i), 0.48f},
                                    t, masks.allowedMask, masks.singleDirOnlyMask);
        t += 16;
        if (ev.fireNow && (ev.direction == DirectionType::Left || ev.direction == DirectionType::Right)) {
            anyHorz = true;
        }
    }
    // Now reverse down -> emits Down (scroll up).
    for (int i = 1; i <= 12; ++i) {
        const auto ev = ctl.OnPoint({0.65f, 0.48f + 0.012f * static_cast<float>(i)},
                                    t, masks.allowedMask, masks.singleDirOnlyMask);
        t += 16;
        if (ev.fireNow) {
            if (ev.direction == DirectionType::Down) ++downFires;
            else if (ev.direction != DirectionType::Up) anyHorz = true;
        }
    }
    Check(ctl.IsEngaged() && upFires >= 3 && downFires >= 3 && !anyHorz,
          "Continuous vertical scroll reverses Up<->Down cleanly and ignores horizontal jitter",
          "up=" + std::to_string(upFires) + " down=" + std::to_string(downFires));

    // 3. Config JSON round-trip preserves all 4 MouseScroll action types.
    AppConfig cfg;
    cfg.rules = {upScroll, downScroll, rightScroll, leftScroll};
    AppConfig loaded;
    std::wstring err;
    const bool ok = DeserializeConfigJson(SerializeConfigJson(cfg), loaded, err);
    Check(ok && loaded.rules.size() == 4 &&
          loaded.rules[0].actionType == ActionType::MouseScrollDown &&
          loaded.rules[1].actionType == ActionType::MouseScrollUp &&
          loaded.rules[2].actionType == ActionType::MouseScrollRight &&
          loaded.rules[3].actionType == ActionType::MouseScrollLeft,
          "Config JSON round-trip preserves all 4 MouseScroll action types");
}

void TestRuleChannelInsertionAndReorder() {
    auto mkRule = [](uint64_t id, const wchar_t* name, TriggerChannel ch) {
        GestureRule r;
        r.id = id;
        r.name = name;
        r.enabled = true;
        r.triggerChannel = ch;
        r.fingerCount = 1;
        return r;
    };

    // 1. InsertRuleAfterSameChannel groups rules by color channel.
    {
        std::vector<GestureRule> rules = {
            mkRule(1, L"G1", TriggerChannel::Green),
            mkRule(2, L"G2", TriggerChannel::Green),
            mkRule(3, L"Y1", TriggerChannel::Yellow),
            mkRule(4, L"R1", TriggerChannel::Red),
        };
        const size_t posG = InsertRuleAfterSameChannel(rules, mkRule(5, L"G3", TriggerChannel::Green));
        const size_t posY = InsertRuleAfterSameChannel(rules, mkRule(6, L"Y2", TriggerChannel::Yellow));
        const size_t posD = InsertRuleAfterSameChannel(rules, mkRule(7, L"D1", TriggerChannel::None));
        Check(posG == 2 && posY == 4 && posD == 6 &&
              rules.size() == 7 &&
              rules[0].name == L"G1" && rules[1].name == L"G2" && rules[2].name == L"G3" &&
              rules[3].name == L"Y1" && rules[4].name == L"Y2" &&
              rules[5].name == L"R1" && rules[6].name == L"D1",
              "InsertRuleAfterSameChannel inserts after last same-channel rule and appends new channels");
    }

    // 2. AddSelectedPresets also groups newly added Green presets after existing Green rules.
    {
        AppConfig cfg;
        cfg.rules = {
            mkRule(1, L"CustomG", TriggerChannel::Green),
            mkRule(2, L"CustomY", TriggerChannel::Yellow),
            mkRule(3, L"CustomR", TriggerChannel::Red),
        };
        cfg.nextRuleId = 4;
        size_t skipped = 0;
        const size_t added = AddSelectedPresets(cfg, {0}, skipped); // index 0 = Green 复制
        Check(added == 1 && skipped == 0 && cfg.rules.size() == 4 &&
              cfg.rules[0].name == L"CustomG" &&
              cfg.rules[1].triggerChannel == TriggerChannel::Green &&
              cfg.rules[2].name == L"CustomY" &&
              cfg.rules[3].name == L"CustomR",
              "AddSelectedPresets places new Green preset immediately after existing Green rules");
    }

    // 3. MoveRuleInConfig on full list (forward, backward, to end, and no-op).
    {
        std::vector<GestureRule> rules = {
            mkRule(1, L"A", TriggerChannel::Green),
            mkRule(2, L"B", TriggerChannel::Green),
            mkRule(3, L"C", TriggerChannel::Yellow),
            mkRule(4, L"D", TriggerChannel::Red),
        };
        const std::vector<size_t> full = {0, 1, 2, 3};
        const bool noop1 = MoveRuleInConfig(rules, full, 1, 1);
        const bool noop2 = MoveRuleInConfig(rules, full, 1, 2);
        const bool fwd = MoveRuleInConfig(rules, full, 0, 2); // -> [B, A, C, D]
        const bool bwd = MoveRuleInConfig(rules, full, 3, 1); // -> [B, D, A, C]
        const bool toEnd = MoveRuleInConfig(rules, full, 0, 4); // -> [D, A, C, B]
        Check(!noop1 && !noop2 && fwd && bwd && toEnd &&
              rules[0].name == L"D" && rules[1].name == L"A" &&
              rules[2].name == L"C" && rules[3].name == L"B",
              "MoveRuleInConfig handles forward, backward, to-end, and no-op moves cleanly");
    }

    // 4. MoveRuleInConfig on a filtered scope subset preserves non-displayed items.
    {
        std::vector<GestureRule> rules = {
            mkRule(1, L"G0", TriggerChannel::Green),
            mkRule(2, L"A0", TriggerChannel::Green), // displayed 0 (idx 1)
            mkRule(3, L"G1", TriggerChannel::Yellow),
            mkRule(4, L"G2", TriggerChannel::Yellow),
            mkRule(5, L"A1", TriggerChannel::Yellow), // displayed 1 (idx 4)
            mkRule(6, L"G3", TriggerChannel::Red),
            mkRule(7, L"A2", TriggerChannel::Red),    // displayed 2 (idx 6)
        };
        const std::vector<size_t> sub = {1, 4, 6};
        // Move displayed 2 (A2) before displayed 0 (A0): A2 inserted at idx 1.
        const bool movedUp = MoveRuleInConfig(rules, sub, 2, 0);
        Check(movedUp &&
              rules[0].name == L"G0" && rules[1].name == L"A2" && rules[2].name == L"A0" &&
              rules[3].name == L"G1" && rules[4].name == L"G2" && rules[5].name == L"A1" &&
              rules[6].name == L"G3",
              "MoveRuleInConfig reorders correctly within a filtered scope subset");
    }
}

void TestModifierOnlyHotkeys() {
    const auto& catalog = GetVirtualKeyCatalog();
    Check(!catalog.empty() && catalog.front().vk == 0,
          "Virtual key catalog lists modifier-only (vk=0) first");

    const HotkeySpec ctrlOnly{true, false, false, false, 0};
    const HotkeySpec altOnly{false, true, false, false, 0};
    const HotkeySpec shiftOnly{false, false, true, false, 0};
    const HotkeySpec winOnly{false, false, false, true, 0};
    const HotkeySpec ctrlShift{true, false, true, false, 0};
    Check(FormatHotkeyText(ctrlOnly) == L"Ctrl" &&
          FormatHotkeyText(altOnly) == L"Alt" &&
          FormatHotkeyText(shiftOnly) == L"Shift" &&
          FormatHotkeyText(winOnly) == L"Win" &&
          FormatHotkeyText(ctrlShift) == L"Ctrl + Shift",
          "FormatHotkeyText formats modifier-only hotkeys cleanly");

    Check(ClassifyNativeShortcut(ctrlOnly, false) == NativeShortcutKind::None &&
          ClassifyNativeShortcut(ctrlOnly, true) == NativeShortcutKind::None &&
          ClassifyNativeShortcut(ctrlShift, false) == NativeShortcutKind::None &&
          ClassifyNativeShortcut(ctrlShift, true) == NativeShortcutKind::None,
          "ClassifyNativeShortcut routes Ctrl and Ctrl+Shift only to SendInput");

    AppConfig src;
    GestureRule r;
    r.id = src.nextRuleId++;
    r.name = L"仅Ctrl";
    r.enabled = true;
    r.triggerChannel = TriggerChannel::Green;
    r.fingerCount = 1;
    r.kind = GestureKind::Tap;
    r.actionType = ActionType::Hotkey;
    r.hotkey = ctrlOnly;
    src.rules.push_back(r);

    const std::string json = SerializeConfigJson(src);
    AppConfig parsed;
    std::wstring err;
    const bool ok = DeserializeConfigJson(json, parsed, err);
    Check(ok && parsed.rules.size() == 1 &&
          parsed.rules[0].hotkey.ctrl &&
          !parsed.rules[0].hotkey.alt &&
          !parsed.rules[0].hotkey.shift &&
          !parsed.rules[0].hotkey.win &&
          parsed.rules[0].hotkey.vk == 0,
          "Config JSON round-trip preserves modifier-only Ctrl hotkey (vk=0)");
}

void TestJsonParserHardening() {
    AppConfig cfg;
    std::wstring err;

    // 1. Deep nesting attack (>64 levels) must fail cleanly without stack overflow.
    std::string deep = "{\"extra\":";
    for (int i = 0; i < 80; ++i) deep += "[";
    deep += "0";
    for (int i = 0; i < 80; ++i) deep += "]";
    deep += "}";
    Check(!DeserializeConfigJson(deep, cfg, err), "Deeply nested JSON rejected cleanly");

    // 2. Non-finite numbers (NaN, Infinity), hex literals, leading +, trailing garbage.
    Check(!DeserializeConfigJson("{\"minScore\":NaN}", cfg, err), "JSON NaN rejected");
    Check(!DeserializeConfigJson("{\"minScore\":Infinity}", cfg, err), "JSON Infinity rejected");
    Check(!DeserializeConfigJson("{\"minScore\":0x10}", cfg, err), "JSON hex number rejected");
    Check(!DeserializeConfigJson("{\"minScore\":+0.72}", cfg, err), "JSON leading + rejected");
    Check(!DeserializeConfigJson("{\"enabled\":true} trailing", cfg, err), "JSON trailing garbage rejected");
    Check(!DeserializeConfigJson("{\"rules\":[{\"name\":\"bad\nctrl\"}]}", cfg, err), "JSON unescaped control char rejected");
    Check(!DeserializeConfigJson("{\"rules\":[{\"name\":\"\\uDC00\"}]}", cfg, err), "JSON lone low surrogate rejected");

    // 3. Large 64-bit rule ID (>2^53) round-trips without precision loss.
    AppConfig big;
    big.nextRuleId = 9007199254740999ULL;
    GestureRule r;
    r.id = 9007199254740995ULL;
    r.name = L"BigID";
    big.triggerBarScale = 1.25f;
    big.triggerBarIdleAlpha = 96;
    big.triggerBarAutoShowHint = true;
    big.allowElevatedRunCommand = true;
    big.uiThemeMode = 2;
    big.rules.push_back(r);
    AppConfig bigOut;
    const bool bigOk = DeserializeConfigJson(SerializeConfigJson(big), bigOut, err);
    Check(bigOk && bigOut.rules.size() == 1 &&
          bigOut.rules[0].id == 9007199254740995ULL &&
          bigOut.nextRuleId == 9007199254740999ULL &&
          std::fabs(bigOut.triggerBarScale - 1.25f) < 0.002f &&
          bigOut.triggerBarIdleAlpha == 96 &&
          bigOut.triggerBarAutoShowHint &&
          bigOut.allowElevatedRunCommand &&
          bigOut.uiThemeMode == 2,
          "JSON preserves 64-bit IDs and all v1.2 config fields");

    // 4. Out-of-range values clamp cleanly.
    AppConfig clamped;
    const bool clampOk = DeserializeConfigJson(
        "{\"triggerBarScale\":9.0,\"triggerBarIdleAlpha\":5,\"uiThemeMode\":99}", clamped, err);
    Check(clampOk &&
          std::fabs(clamped.triggerBarScale - 1.40f) < 0.001f &&
          clamped.triggerBarIdleAlpha == 60 &&
          clamped.uiThemeMode == 2,
          "JSON clamps out-of-range bar scale, alpha, and theme mode");
}

void TestHidEdgeCases() {
    // 1. Hybrid multi-slot descriptor (5 slots): pkt1 has 2 active + 3 zero empty slots for ContactCount=3.
    HidFrameAssembler assembler;
    TouchFrame frame;
    const bool p1 = assembler.ProcessReport(
        3,
        {{1, true, 0.2f, 0.3f}, {2, true, 0.4f, 0.5f},
         {0, false, 0.0f, 0.0f}, {0, false, 0.0f, 0.0f}, {0, false, 0.0f, 0.0f}},
        100, 1.5f, frame);
    Check(!p1, "HID hybrid 5-slot packet 1 (2 active + 3 empty) does NOT emit prematurely");
    const bool p2 = assembler.ProcessReport(
        0,
        {{3, true, 0.6f, 0.7f},
         {0, false, 0.0f, 0.0f}, {0, false, 0.0f, 0.0f}, {0, false, 0.0f, 0.0f}, {0, false, 0.0f, 0.0f}},
        101, 1.5f, frame);
    Check(p2 && frame.contacts.size() == 3, "HID hybrid 5-slot packet 2 emits all 3 contacts");

    // 2. 32-bit signed axis normalization handles negative values accurately.
    const float mid = HidTouchParser::NormalizeAxisValueForTest(0u, -100, 100, 32, true);
    const float lo = HidTouchParser::NormalizeAxisValueForTest(static_cast<ULONG>(-100), -100, 100, 32, true);
    const float hi = HidTouchParser::NormalizeAxisValueForTest(100u, -100, 100, 32, true);
    Check(std::fabs(lo - 0.0f) < 0.001f && std::fabs(mid - 0.5f) < 0.001f && std::fabs(hi - 1.0f) < 0.001f,
          "HID 32-bit signed axis normalization maps [-100,0,100] -> [0,0.5,1]");
}

void TestAutostartPathMatching() {
    Check(DoesAutostartValueMatchExe(L"\"C:\\Apps\\TouchKey\\TouchKey.exe\" --minimized",
                                     L"c:\\apps\\touchkey\\touchkey.exe"),
          "Autostart matches quoted path with args case-insensitively");
    Check(DoesAutostartValueMatchExe(L"C:\\Apps\\TouchKey.exe --minimized",
                                     L"C:\\Apps\\TouchKey.exe"),
          "Autostart matches unquoted path with args");
    Check(!DoesAutostartValueMatchExe(L"\"C:\\OldDir\\TouchKey.exe\" --minimized",
                                      L"C:\\NewDir\\TouchKey.exe"),
          "Autostart detects moved exe path mismatch");
    Check(!DoesAutostartValueMatchExe(L"\"C:\\BrokenQuote\\TouchKey.exe",
                                      L"C:\\BrokenQuote\\TouchKey.exe"),
          "Autostart rejects malformed unclosed quote");
}

void TestRuleConflictAndTapEdgeCases() {
    // 1. FindConflictingRuleIndex honors enabled flag and excludeIndex.
    AppConfig cfg;
    GestureRule r1;
    r1.id = 1;
    r1.name = L"R1";
    r1.enabled = true;
    r1.triggerChannel = TriggerChannel::Green;
    r1.fingerCount = 1;
    r1.kind = GestureKind::Direction;
    r1.direction = DirectionType::DownLeft;
    cfg.rules.push_back(r1);

    GestureRule r2 = r1;
    r2.id = 2;
    r2.name = L"R2";
    Check(FindConflictingRuleIndex(cfg, r2, -1) == 0, "FindConflictingRuleIndex detects conflict");
    Check(FindConflictingRuleIndex(cfg, r2, 0) == -1, "FindConflictingRuleIndex ignores excluded index");
    cfg.rules[0].enabled = false;
    Check(FindConflictingRuleIndex(cfg, r2, -1) == -1, "FindConflictingRuleIndex ignores disabled rules");

    // 2. TapDisambiguator flushes far-apart 2nd tap instead of merging into DoubleTap.
    TapDisambiguator dis;
    CompletedStroke t1;
    t1.triggerChannel = TriggerChannel::Yellow;
    t1.fingerCount = 1;
    t1.isTap = true;
    t1.tapCount = 1;
    t1.points = {{0.20f, 0.20f}};

    CompletedStroke t2 = t1;
    t2.points = {{0.80f, 0.80f}};

    const auto out1 = dis.SubmitTap(t1, 1000, true);
    const auto out2 = dis.SubmitTap(t2, 1100, true);
    CompletedStroke flushed;
    const bool hasFlushed = dis.FlushPending(flushed);
    Check(out1.empty() && out2.size() == 1 && out2[0].tapCount == 1 &&
          hasFlushed && flushed.tapCount == 1,
          "TapDisambiguator splits far-apart taps instead of merging into DoubleTap");
}

void TestActionExecutorSerialQueueAndGuards() {
    InitActionExecutor();
    ShutdownActionExecutor();
    // Double shutdown must be idempotent and safe.
    ShutdownActionExecutor();
    Check(IsShellWindowClassName(L"Progman") &&
          IsShellWindowClassName(L"WorkerW") &&
          IsShellWindowClassName(L"Shell_TrayWnd") &&
          IsShellWindowClassName(L"Shell_SecondaryTrayWnd") &&
          !IsShellWindowClassName(L"Notepad"),
          "ActionExecutor lifecycle is idempotent and shell window guard classifies accurately");
}

int main() {
    TestBuiltinShapesWithJitterAndTilt();
    TestFalsePositiveRejection();
    TestDirectionSwipesAndCurvedRejection();
    TestAsyncLandingAndLifting();
    TestRulePrecedenceAndCustomShape();
    TestHidFrameAssembler();
    TestConfigJsonRoundTrip();
    TestLegacyEdgeConfigMigration();
    TestCommonPresetsAndDefaults();
    TestCheatSheetFilteringAndCustomHint();
    TestNativeShortcutClassification();
    TestVirtualTouchpadWindowMatching();
    TestRealHandwritingAndFlicker();
    TestReverseShapesAnd13x13Matrix();
    TestNewShapesAndFullCrossConfusion();
    TestTriggerChannelAndForceFinish();
    TestContinuousArrowAndJoystickHint();
    TestDiagonalDirectionsAndChannelTwoFinger();
    TestTapDoubleTapAndMouseActions();
    TestMouseScrollActionsAndContinuousScroll();
    TestRuleChannelInsertionAndReorder();
    TestModifierOnlyHotkeys();
    TestJsonParserHardening();
    TestHidEdgeCases();
    TestAutostartPathMatching();
    TestRuleConflictAndTapEdgeCases();
    TestActionExecutorSerialQueueAndGuards();

    std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
