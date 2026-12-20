#include "../src/action_executor.h"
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
        BuiltinShapeType::ShapeW
    };
    const char* names[kBuiltinShapeCount] = {"ShapeS", "ShapeZ", "ShapeL", "ShapeO", "ShapeV", "ShapeC", "ShapeW"};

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
    Check(crossConfusionOk, "7x7 built-in shape pairwise cross-confusion (<0.75)", worstDetail);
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

    // Round-trip EdgeNavigation rule with fingerCount = 1
    AppConfig edgeCfg;
    GestureRule er;
    er.id = 9;
    er.name = L"左边缘返回";
    er.enabled = true;
    er.fingerCount = 1;
    er.kind = GestureKind::EdgeNavigation;
    er.edgeGesture = EdgeGestureType::BottomSwipeUpHold;
    er.actionType = ActionType::Hotkey;
    er.hotkey = {false, false, false, true, 0x09};
    edgeCfg.rules.push_back(er);

    AppConfig edgeLoaded;
    std::wstring edgeErr;
    const bool edgeOk = DeserializeConfigJson(SerializeConfigJson(edgeCfg), edgeLoaded, edgeErr);
    Check(edgeOk && edgeLoaded.rules.size() == 1 &&
          edgeLoaded.rules[0].fingerCount == 1 &&
          edgeLoaded.rules[0].kind == GestureKind::EdgeNavigation &&
          edgeLoaded.rules[0].edgeGesture == EdgeGestureType::BottomSwipeUpHold,
          "Config JSON EdgeNavigation round-trip matches");
}

CompletedStroke RunSingleFingerStroke(float aspect,
                                      const std::vector<std::pair<uint64_t, Point2D>>& samples,
                                      uint64_t liftTimestampMs,
                                      bool& outEmitted) {
    MultiTouchStrokeTracker tracker;
    CompletedStroke completed;
    outEmitted = false;
    for (const auto& s : samples) {
        TouchFrame f;
        f.timestampMs = s.first;
        f.aspectRatio = aspect;
        f.contacts = {{1, s.second.x * aspect, s.second.y}};
        if (tracker.PushFrame(f, completed)) {
            outEmitted = true;
        }
    }
    TouchFrame up;
    up.timestampMs = liftTimestampMs;
    up.aspectRatio = aspect;
    if (tracker.PushFrame(up, completed)) {
        outEmitted = true;
    }
    return completed;
}

void TestEdgeNavigationGestures() {
    constexpr float kAspect = 16.0f / 9.0f;
    bool emitted = false;
    EdgeGestureType edge = EdgeGestureType::LeftSwipeRight;
    float straight = 0.0f;

    // 1. Left edge swipe right
    auto cs = RunSingleFingerStroke(kAspect, {
        {100, {0.01f, 0.50f}}, {120, {0.05f, 0.50f}}, {140, {0.10f, 0.50f}}, {160, {0.15f, 0.51f}}
    }, 170, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::LeftSwipeRight,
          "Edge LeftSwipeRight");

    // 2. Right edge swipe left
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.99f, 0.45f}}, {120, {0.94f, 0.45f}}, {140, {0.89f, 0.45f}}, {160, {0.84f, 0.46f}}
    }, 170, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::RightSwipeLeft,
          "Edge RightSwipeLeft");

    // 3. Bottom edge quick swipe up
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.50f, 0.99f}}, {120, {0.50f, 0.90f}}, {140, {0.50f, 0.80f}}, {160, {0.50f, 0.72f}}
    }, 175, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::BottomSwipeUp,
          "Edge BottomSwipeUp");

    // 4. Bottom edge swipe up and hold (simulate HID suppressing packets while finger stays stationary!)
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.50f, 0.99f}}, {130, {0.50f, 0.88f}}, {170, {0.50f, 0.78f}}, {200, {0.50f, 0.72f}}
    }, 480, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::BottomSwipeUpHold,
          "Edge BottomSwipeUpHold (HID stationary suppression)",
          "endHoldMs=" + std::to_string(cs.endHoldMs));

    // 5. Bottom edge swipe left
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.60f, 0.98f}}, {120, {0.54f, 0.98f}}, {140, {0.48f, 0.98f}}, {160, {0.42f, 0.97f}}
    }, 175, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::BottomSwipeLeft,
          "Edge BottomSwipeLeft");

    // 6. Bottom edge swipe right
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.40f, 0.98f}}, {120, {0.46f, 0.98f}}, {140, {0.52f, 0.98f}}, {160, {0.58f, 0.97f}}
    }, 175, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::BottomSwipeRight,
          "Edge BottomSwipeRight");

    // 7. Top edge swipe down
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.50f, 0.01f}}, {120, {0.50f, 0.08f}}, {140, {0.50f, 0.16f}}, {160, {0.50f, 0.24f}}
    }, 175, emitted);
    Check(emitted && ClassifyEdgeGesture(cs, edge, straight) && edge == EdgeGestureType::TopSwipeDown,
          "Edge TopSwipeDown");

    // 8. Middle-screen single-finger swipe MUST NOT emit or match
    cs = RunSingleFingerStroke(kAspect, {
        {100, {0.30f, 0.50f}}, {120, {0.40f, 0.50f}}, {140, {0.50f, 0.50f}}, {160, {0.60f, 0.50f}}
    }, 175, emitted);
    Check(!emitted, "Middle-screen single-finger swipe ignored");

    // 9. App-specific EdgeNavigation rule overrides global rule
    GestureRule gRule;
    gRule.id = 1;
    gRule.name = L"Global Back";
    gRule.enabled = true;
    gRule.fingerCount = 1;
    gRule.kind = GestureKind::EdgeNavigation;
    gRule.edgeGesture = EdgeGestureType::LeftSwipeRight;

    GestureRule aRule;
    aRule.id = 2;
    aRule.name = L"App Back";
    aRule.enabled = true;
    aRule.fingerCount = 1;
    aRule.kind = GestureKind::EdgeNavigation;
    aRule.edgeGesture = EdgeGestureType::LeftSwipeRight;
    aRule.targetProcess = L"edge.exe";

    auto leftCs = RunSingleFingerStroke(kAspect, {
        {100, {0.01f, 0.50f}}, {120, {0.06f, 0.50f}}, {140, {0.12f, 0.50f}}
    }, 155, emitted);
    Check(EvaluateCompletedStroke(leftCs, L"edge.exe", {gRule, aRule}).ruleIndex == 1,
          "EdgeNavigation app-specific rule beats global");
    Check(EvaluateCompletedStroke(leftCs, L"notepad.exe", {gRule, aRule}).ruleIndex == 0,
          "EdgeNavigation wrong app falls back to global");
}

void TestCommonPresetsAndDefaults() {
    AppConfig cfg;
    PopulateFirstRunDefaultRules(cfg);
    Check(cfg.rules.size() == 12, "First-run defaults populate 12 core rules",
          "count=" + std::to_string(cfg.rules.size()));

    // Verify all 12 defaults are mutually distinct and include Green 1-finger O cheat-sheet,
    // Red 1-finger Up touch keyboard, and Red 1-finger Down virtual touchpad.
    bool zeroConflict = true;
    bool hasCheatSheetToggle = false;
    bool hasRedTouchKb = false;
    bool hasRedVirtualTouchpad = false;
    int defaultColorCount = 0;
    int defaultDirectCount = 0;
    for (size_t i = 0; i < cfg.rules.size(); ++i) {
        const auto& r = cfg.rules[i];
        AppConfig others;
        for (size_t j = 0; j < cfg.rules.size(); ++j) {
            if (i != j) others.rules.push_back(cfg.rules[j]);
        }
        if (HasSameGestureAndScope(others, r)) {
            zeroConflict = false;
        }
        if (r.triggerChannel == TriggerChannel::None) ++defaultDirectCount;
        else ++defaultColorCount;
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
    }
    Check(zeroConflict, "First-run defaults have zero internal gesture conflicts");
    Check(defaultColorCount == 12 && defaultDirectCount == 0,
          "First-run defaults comprise 12 color-channel rules",
          "color=" + std::to_string(defaultColorCount) + " direct=" + std::to_string(defaultDirectCount));
    Check(hasCheatSheetToggle, "First-run defaults include Green 1-finger O cheat-sheet toggle");
    Check(hasRedTouchKb && hasRedVirtualTouchpad,
          "First-run defaults include Red Up touch keyboard and Red Down virtual touchpad");

    // Verify AddSelectedPresets deduplicates cleanly.
    size_t skipped = 0;
    const size_t addedDup = AddSelectedPresets(cfg, {0, 1, 2, 10, 5}, skipped);
    Check(addedDup == 0 && skipped == 5 && cfg.rules.size() == 12,
          "AddSelectedPresets skips duplicate gestures cleanly");

    // Adding a new preset succeeds while skipping duplicates.
    const size_t addedMix = AddSelectedPresets(cfg, {0, 4}, skipped); // 0=复制(dup), 4=保存(new)
    Check(addedMix == 1 && skipped == 1 && cfg.rules.size() == 13,
          "AddSelectedPresets adds new preset and skips duplicate");

    // Verify deduplicated 28-rule catalog breakdown and zero duplicate names.
    const auto& catalog = GetCommonPresetCatalog();
    size_t leftEdgeIdx = catalog.size();
    int greenCount = 0, yellowCount = 0, redCount = 0;
    int edgeNavCount = 0;
    bool zeroNameDup = true;
    for (size_t i = 0; i < catalog.size(); ++i) {
        const std::wstring cat = catalog[i].category;
        if (cat == L"绿键 · 常用编辑与方向") ++greenCount;
        else if (cat == L"黄键 · 标签与选区截图") ++yellowCount;
        else if (cat == L"红键 · 窗口与系统控制") ++redCount;
        else if (cat == L"免按直触 · 手机边缘导航") {
            ++edgeNavCount;
            if (catalog[i].rule.edgeGesture == EdgeGestureType::LeftSwipeRight) {
                leftEdgeIdx = i;
            }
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
    Check(catalog.size() == 28 && greenCount == 10 && yellowCount == 8 && redCount == 4 &&
          edgeNavCount == 6 && zeroNameDup &&
          quickArrows == 4 && quickShiftArrows == 4,
          "Deduplicated 28-rule catalog breakdown and quick arrows verified",
          "cat=" + std::to_string(catalog.size()) + " g=" + std::to_string(greenCount) +
          " y=" + std::to_string(yellowCount) + " r=" + std::to_string(redCount) +
          " edge=" + std::to_string(edgeNavCount));

    // Verify replaceConflicts=true overwrites a conflicting user rule in-place (LeftSwipeRight).
    if (leftEdgeIdx < catalog.size()) {
        AppConfig conflictCfg;
        GestureRule existing;
        existing.id = conflictCfg.nextRuleId++;
        existing.name = L"旧左边缘规则";
        existing.enabled = true;
        existing.fingerCount = 1;
        existing.kind = GestureKind::EdgeNavigation;
        existing.edgeGesture = EdgeGestureType::LeftSwipeRight;
        conflictCfg.rules.push_back(existing);
        const size_t beforeCount = conflictCfg.rules.size();
        size_t repSkipped = 0;
        const size_t repAdded = AddSelectedPresets(conflictCfg, {leftEdgeIdx}, repSkipped, true);
        bool replacedOk = false;
        for (const auto& r : conflictCfg.rules) {
            if (r.kind == GestureKind::EdgeNavigation &&
                r.edgeGesture == EdgeGestureType::LeftSwipeRight &&
                r.name == L"左边缘返回") {
                replacedOk = true;
            }
        }
        Check(repAdded == 1 && repSkipped == 0 && conflictCfg.rules.size() == beforeCount && replacedOk,
              "AddSelectedPresets with replaceConflicts=true replaces matching gesture");
    } else {
        Check(false, "Locate LeftSwipeRight edge preset index");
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
    Check(gEntries.size() == 2 && gEntries[0].nameText == L"AppGreen" && gEntries[0].appSpecific,
          "CollectChannelCheatSheetEntries filters by channel, app, and enabled state");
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

    // 6. FindMatchingArrowDirectionRule matches Green arrow & Yellow Shift+arrow, skips Red Max/Min.
    {
        AppConfig cfg;
        const auto& catalog = GetCommonPresetCatalog();
        std::vector<size_t> allIdx(catalog.size());
        for (size_t i = 0; i < catalog.size(); ++i) allIdx[i] = i;
        size_t skipped = 0;
        AddSelectedPresets(cfg, allIdx, skipped);

        const int gLeft = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Green, 1, DirectionType::Left, L"notepad.exe");
        const int yUp = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Yellow, 1, DirectionType::Up, L"notepad.exe");
        const int rUp = FindMatchingArrowDirectionRule(cfg.rules, TriggerChannel::Red, 1, DirectionType::Up, L"notepad.exe");
        Check(gLeft >= 0 && cfg.rules[static_cast<size_t>(gLeft)].hotkey.vk == VK_LEFT &&
              !cfg.rules[static_cast<size_t>(gLeft)].hotkey.shift &&
              yUp >= 0 && cfg.rules[static_cast<size_t>(yUp)].hotkey.vk == VK_UP &&
              cfg.rules[static_cast<size_t>(yUp)].hotkey.shift &&
              rUp == -1,
              "FindMatchingArrowDirectionRule matches Green arrows & Yellow Shift+arrows, skips Red Max/Min");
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

int main() {
    TestBuiltinShapesWithJitterAndTilt();
    TestFalsePositiveRejection();
    TestDirectionSwipesAndCurvedRejection();
    TestAsyncLandingAndLifting();
    TestRulePrecedenceAndCustomShape();
    TestHidFrameAssembler();
    TestConfigJsonRoundTrip();
    TestEdgeNavigationGestures();
    TestCommonPresetsAndDefaults();
    TestCheatSheetFilteringAndCustomHint();
    TestNativeShortcutClassification();
    TestVirtualTouchpadWindowMatching();
    TestRealHandwritingAndFlicker();
    TestReverseShapesAnd13x13Matrix();
    TestTriggerChannelAndForceFinish();
    TestContinuousArrowAndJoystickHint();

    std::cout << "\nSummary: " << g_passed << " passed, " << g_failed << " failed.\n";
    return (g_failed == 0) ? 0 : 1;
}
