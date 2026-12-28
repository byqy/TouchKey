#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace touchkey {

struct Point2D {
    float x = 0.0f;
    float y = 0.0f;
};

struct TouchContact {
    uint32_t id = 0;
    float x = 0.0f; // aspect-corrected x (raw_norm_x * aspect)
    float y = 0.0f; // normalized y [0, 1]
};

struct TouchFrame {
    uint64_t timestampMs = 0;
    float aspectRatio = 1.0f;
    std::vector<TouchContact> contacts;
};

enum class GestureKind {
    Direction = 0,
    BuiltinShape = 1,
    CustomShape = 2,
    // 3 was legacy EdgeNavigation (removed in v1.1, skipped on JSON load)
    Tap = 4,
    DoubleTap = 5
};

enum class TriggerChannel {
    None = 0,
    Green = 1,
    Yellow = 2,
    Red = 3
};

enum class DirectionType {
    Up = 0,
    Down = 1,
    Left = 2,
    Right = 3,
    UpLeft = 4,
    UpRight = 5,
    DownLeft = 6,
    DownRight = 7
};

constexpr int kDirectionCount = 8;

enum class BuiltinShapeType {
    ShapeS = 0,
    ShapeZ = 1,
    ShapeL = 2,
    ShapeO = 3,
    ShapeV = 4,
    ShapeC = 5,
    ShapeW = 6,
    ChevronRight = 7,
    ChevronLeft = 8,
    Caret = 9,
    ShapeM = 10
};

constexpr int kBuiltinShapeCount = 11;

struct HotkeySpec {
    bool ctrl = false;
    bool alt = false;
    bool shift = false;
    bool win = false;
    uint16_t vk = 0;
};

enum class ActionType {
    Hotkey = 0,
    CloseWindow = 1,
    MinimizeWindow = 2,
    ToggleMaximize = 3,
    ToggleTouchKeyboard = 4,
    RunCommand = 5,
    ToggleCheatSheet = 6,
    ToggleVirtualTouchpad = 7,
    MouseLeftClick = 8,
    MouseLeftDoubleClick = 9,
    MouseRightClick = 10,
    MouseRightDoubleClick = 11,
    MouseScrollDown = 12,
    MouseScrollUp = 13,
    MouseScrollRight = 14,
    MouseScrollLeft = 15
};

constexpr int kActionTypeCount = 16;

struct GestureRule {
    uint64_t id = 0;
    std::wstring name;
    bool enabled = true;
    int fingerCount = 2; // 1 (color channel), 2, 3, or 4
    GestureKind kind = GestureKind::Direction;
    DirectionType direction = DirectionType::Down;
    BuiltinShapeType builtinShape = BuiltinShapeType::ShapeS;
    TriggerChannel triggerChannel = TriggerChannel::None;
    bool reverseShape = false;
    std::vector<Point2D> customPoints; // normalized template points
    std::wstring targetProcess;        // empty = global, else lowercase exe basename
    ActionType actionType = ActionType::Hotkey;
    HotkeySpec hotkey;
    std::wstring commandPath;
    std::wstring commandArgs;
};

struct CompletedStroke {
    int fingerCount = 0;
    uint64_t durationMs = 0;
    uint64_t endHoldMs = 0;
    float screenAspect = 1.0f;
    TriggerChannel triggerChannel = TriggerChannel::None;
    bool isTap = false;
    int tapCount = 0; // 1 = single tap, 2 = double tap
    std::vector<Point2D> points;
};

struct RecognitionResult {
    bool matched = false;
    int ruleIndex = -1;
    int fingerCount = 0;
    std::wstring detectedLabel;
    float score = 0.0f;
    std::vector<Point2D> stroke;
};

class MultiTouchStrokeTracker {
public:
    void SetAllowSingleFingerAnywhere(bool allow) { allowSingleFingerAnywhere_ = allow; }
    bool PushFrame(const TouchFrame& frame, CompletedStroke& outCompleted);
    bool OnTimeout(uint64_t nowMs, CompletedStroke& outCompleted);
    bool ForceFinish(uint64_t timestampMs, CompletedStroke& outCompleted);
    void Reset();

    bool IsActive() const { return active_; }
    int PeakFingerCount() const { return peakFingerCount_; }
    const std::vector<Point2D>& LiveCentroidStroke() const { return stroke_; }
    const std::vector<TouchContact>& LastContacts() const { return lastContacts_; }

private:
    bool EmitIfValid(uint64_t liftTimestampMs, CompletedStroke& outCompleted);

    bool allowSingleFingerAnywhere_ = false;
    bool active_ = false;
    bool frozen_ = false;
    int peakFingerCount_ = 0;
    float screenAspect_ = 1.0f;
    uint64_t startTimeMs_ = 0;
    uint64_t lastFrameMs_ = 0;
    uint64_t lastSignificantMoveMs_ = 0;
    uint64_t freezeStartMs_ = 0;
    float startSpread_ = 0.0f;
    float maxSpreadDelta_ = 0.0f;
    std::vector<Point2D> stroke_;
    std::vector<uint64_t> strokeTimestamps_;
    std::vector<TouchContact> lastContacts_;
};

// Pure geometry / template helpers (exposed for unit tests and UI previews)
float ComputePathLength(const std::vector<Point2D>& pts);
void ComputeBoundingBox(const std::vector<Point2D>& pts, float& minX, float& maxX, float& minY, float& maxY);
float ComputeAspectRatio(const std::vector<Point2D>& pts);
std::vector<Point2D> NormalizeTemplate(const std::vector<Point2D>& pts);
std::vector<Point2D> GetBuiltinShapeRaw(BuiltinShapeType shape, bool reversed = false);
const std::vector<Point2D>& GetBuiltinShapeNormalized(BuiltinShapeType shape);
const std::vector<std::vector<Point2D>>& GetBuiltinShapeVariants(BuiltinShapeType shape, bool reversed = false);
float MatchShapeScore(const std::vector<Point2D>& candidateNorm,
                      const std::vector<Point2D>& templateNorm,
                      bool is2DShapeGuard = true,
                      float candidateAspectRatio = 1.0f);

bool ClassifyDirection(const std::vector<Point2D>& stroke,
                       DirectionType& outDir,
                       float& outStraightness,
                       float& outNetDist);

bool IsBuiltinShapeReversible(BuiltinShapeType shape);
std::wstring TriggerChannelDisplayName(TriggerChannel ch);
std::wstring TriggerChannelShortBadge(TriggerChannel ch);
std::wstring DirectionDisplayName(DirectionType dir);
std::wstring BuiltinShapeDisplayName(BuiltinShapeType shape, bool reversed = false);
std::wstring RuleGestureDisplayText(const GestureRule& rule, bool includeChannelBadge = true);

struct ContinuousArrowEvent {
    bool engaged = false;
    bool fireNow = false;
    DirectionType direction = DirectionType::Right;
};

class ContinuousArrowController {
public:
    void Reset();
    ContinuousArrowEvent OnPoint(const Point2D& pt,
                                 uint64_t nowMs,
                                 uint8_t allowedDirMask = 0x0F,
                                 uint8_t singleDirOnlyMask = 0x00);
    ContinuousArrowEvent OnTick(uint64_t nowMs,
                                uint8_t allowedDirMask = 0x0F,
                                uint8_t singleDirOnlyMask = 0x00);
    bool IsEngaged() const { return engaged_; }

private:
    bool hasStart_ = false;
    bool engaged_ = false;
    bool lockedSingleDir_ = false;
    Point2D startPt_{};
    Point2D lastPt_{};
    Point2D anchorPt_{};
    float pathLen_ = 0.0f;
    uint64_t startTimeMs_ = 0;
    uint64_t lastMoveMs_ = 0;
    uint64_t lastFireMs_ = 0;
    DirectionType lastDir_ = DirectionType::Right;
};

struct ContinuousDirectionMasks {
    uint8_t allowedMask = 0;       // bits 0..3 for Up/Down/Left/Right
    uint8_t singleDirOnlyMask = 0; // bits 0..3 for single-direction repeat (Backspace/Delete)
};

bool IsArrowDirectionRule(const GestureRule& rule);
bool IsSingleAxisRepeatDirectionRule(const GestureRule& rule);
bool IsMouseScrollDirectionRule(const GestureRule& rule);
bool IsContinuousDirectionRule(const GestureRule& rule);
ContinuousDirectionMasks CollectContinuousDirectionMasks(const std::vector<GestureRule>& rules,
                                                         TriggerChannel channel,
                                                         int fingerCount,
                                                         const std::wstring& foregroundExeLower);
int FindMatchingArrowDirectionRule(const std::vector<GestureRule>& rules,
                                   TriggerChannel channel,
                                   int fingerCount,
                                   DirectionType dir,
                                   const std::wstring& foregroundExeLower);
bool HasAnyArrowDirectionRule(const std::vector<GestureRule>& rules,
                              TriggerChannel channel,
                              int fingerCount,
                              const std::wstring& foregroundExeLower);

bool HasMatchingTapRuleKind(const std::vector<GestureRule>& rules,
                            TriggerChannel channel,
                            int fingerCount,
                            GestureKind tapKind,
                            const std::wstring& foregroundExeLower);

class TapDisambiguator {
public:
    static constexpr uint64_t kDoubleTapWindowMs = 280;

    void Reset();
    bool HasPending() const { return hasPending_; }
    uint64_t PendingExpireMs() const { return pendingExpireMs_; }

    // Submit a newly completed single tap. May output 0, 1, or 2 resolved tap strokes (e.g. flushing an
    // older unrelated pending tap before emitting or buffering the new one).
    std::vector<CompletedStroke> SubmitTap(const CompletedStroke& tapStroke,
                                           uint64_t nowMs,
                                           bool waitForDoubleTap);
    bool PollTimeout(uint64_t nowMs, CompletedStroke& outResolved);
    bool FlushPending(CompletedStroke& outResolved);

private:
    bool hasPending_ = false;
    uint64_t pendingTimeMs_ = 0;
    uint64_t pendingExpireMs_ = 0;
    CompletedStroke pending_{};
};
bool UpdateJoystickHintState(bool currentlyVisible,
                             float dxPx,
                             float showThreshPx,
                             float hideThreshPx);

RecognitionResult EvaluateCompletedStroke(const CompletedStroke& stroke,
                                          const std::wstring& foregroundExeLower,
                                          const std::vector<GestureRule>& rules,
                                          float minScore = 0.72f,
                                          bool computeDiagnosticHint = true);

RecognitionResult EvaluateGesture(int fingerCount,
                                  const std::vector<Point2D>& stroke,
                                  const std::wstring& foregroundExeLower,
                                  const std::vector<GestureRule>& rules,
                                  float minScore = 0.72f,
                                  bool computeDiagnosticHint = true);

} // namespace touchkey
