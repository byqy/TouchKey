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
    EdgeNavigation = 3
};

enum class TriggerChannel {
    None = 0,
    Green = 1,
    Yellow = 2,
    Red = 3
};

enum class EdgeGestureType {
    LeftSwipeRight = 0,     // 左边缘向右滑（返回）
    RightSwipeLeft = 1,     // 右边缘向左滑（返回）
    BottomSwipeUp = 2,      // 底边缘快速上滑（桌面）
    BottomSwipeUpHold = 3,  // 底边缘上滑停顿（多任务）
    BottomSwipeLeft = 4,    // 底边缘向左滑（切换应用）
    BottomSwipeRight = 5,   // 底边缘向右滑（切换应用）
    TopSwipeDown = 6        // 顶边缘向下滑
};

enum class DirectionType {
    Up = 0,
    Down = 1,
    Left = 2,
    Right = 3
};

enum class BuiltinShapeType {
    ShapeS = 0,
    ShapeZ = 1,
    ShapeL = 2,
    ShapeO = 3,
    ShapeV = 4,
    ShapeC = 5,
    ShapeW = 6
};

constexpr int kBuiltinShapeCount = 7;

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
    ToggleVirtualTouchpad = 7
};

struct GestureRule {
    uint64_t id = 0;
    std::wstring name;
    bool enabled = true;
    int fingerCount = 2; // 1 (edge), 2, 3, or 4
    GestureKind kind = GestureKind::Direction;
    DirectionType direction = DirectionType::Down;
    BuiltinShapeType builtinShape = BuiltinShapeType::ShapeS;
    EdgeGestureType edgeGesture = EdgeGestureType::LeftSwipeRight;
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
    bool singleFingerEdgeEligible_ = false;
    int peakFingerCount_ = 0;
    float screenAspect_ = 1.0f;
    uint64_t startTimeMs_ = 0;
    uint64_t lastFrameMs_ = 0;
    uint64_t lastSignificantMoveMs_ = 0;
    uint64_t freezeStartMs_ = 0;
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

bool ClassifyEdgeGesture(const CompletedStroke& stroke,
                         EdgeGestureType& outEdge,
                         float& outStraightness);

std::wstring TriggerChannelDisplayName(TriggerChannel ch);
std::wstring TriggerChannelShortBadge(TriggerChannel ch);
std::wstring DirectionDisplayName(DirectionType dir);
std::wstring BuiltinShapeDisplayName(BuiltinShapeType shape, bool reversed = false);
std::wstring EdgeGestureDisplayName(EdgeGestureType edge);
std::wstring RuleGestureDisplayText(const GestureRule& rule);

struct ContinuousArrowEvent {
    bool engaged = false;
    bool fireNow = false;
    DirectionType direction = DirectionType::Right;
};

class ContinuousArrowController {
public:
    void Reset();
    ContinuousArrowEvent OnPoint(const Point2D& pt, uint64_t nowMs);
    ContinuousArrowEvent OnTick(uint64_t nowMs);
    bool IsEngaged() const { return engaged_; }

private:
    bool hasStart_ = false;
    bool engaged_ = false;
    Point2D startPt_{};
    Point2D lastPt_{};
    Point2D anchorPt_{};
    float pathLen_ = 0.0f;
    uint64_t startTimeMs_ = 0;
    uint64_t lastMoveMs_ = 0;
    uint64_t lastFireMs_ = 0;
    DirectionType lastDir_ = DirectionType::Right;
};

bool IsArrowDirectionRule(const GestureRule& rule);
int FindMatchingArrowDirectionRule(const std::vector<GestureRule>& rules,
                                   TriggerChannel channel,
                                   int fingerCount,
                                   DirectionType dir,
                                   const std::wstring& foregroundExeLower);
bool HasAnyArrowDirectionRule(const std::vector<GestureRule>& rules,
                              TriggerChannel channel,
                              int fingerCount,
                              const std::wstring& foregroundExeLower);
bool UpdateJoystickHintState(bool currentlyVisible,
                             float dxPx,
                             float showThreshPx,
                             float hideThreshPx);

RecognitionResult EvaluateCompletedStroke(const CompletedStroke& stroke,
                                          const std::wstring& foregroundExeLower,
                                          const std::vector<GestureRule>& rules,
                                          float minScore = 0.72f);

RecognitionResult EvaluateGesture(int fingerCount,
                                  const std::vector<Point2D>& stroke,
                                  const std::wstring& foregroundExeLower,
                                  const std::vector<GestureRule>& rules,
                                  float minScore = 0.72f);

} // namespace touchkey
