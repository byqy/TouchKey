#include "gesture_recognizer.h"
#include "str_util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <sstream>

namespace touchkey {

namespace {

constexpr int kResampleCount = 64;
constexpr float kPi = 3.14159265358979323846f;
constexpr float kDegToRad = kPi / 180.0f;
constexpr float kMaxAngleRad = 20.0f * kDegToRad;
constexpr float kGoldenRatio = 0.6180339887498948482f; // (sqrt(5) - 1) / 2
constexpr float kHalfDiagonalUnit = 0.7071067811865475244f; // 0.5 * sqrt(2)

constexpr uint64_t kMinDurationMs = 40;
constexpr uint64_t kMinSingleChannelDurationMs = 25;
constexpr float kMinStrokePathLen = 0.06f;
constexpr uint64_t kMultiFingerTimeoutMs = 600;
constexpr uint64_t kChannelSingleTimeoutMs = 1800;

constexpr float kMinDirectionNetDist = 0.08f;
constexpr float kMinDirectionStraightness = 0.78f;
constexpr float kHighStraightness = 0.85f;

constexpr float kTemplate2DAspectThreshold = 0.20f;
constexpr float kCandidate2DAspectThreshold = 0.18f;

constexpr float kTapMaxExcursion = 0.028f;
constexpr float kTapMaxSpreadDelta = 0.022f;
constexpr uint64_t kTapMaxDurationMs = 300;
constexpr float kDoubleTapMaxDist = 0.085f;

float Distance(const Point2D& a, const Point2D& b) {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    return std::sqrt(dx * dx + dy * dy);
}

Point2D ComputeCentroid(const std::vector<Point2D>& pts) {
    if (pts.empty()) {
        return {};
    }
    double sx = 0.0;
    double sy = 0.0;
    for (const auto& p : pts) {
        sx += p.x;
        sy += p.y;
    }
    return {
        static_cast<float>(sx / static_cast<double>(pts.size())),
        static_cast<float>(sy / static_cast<double>(pts.size()))
    };
}

Point2D ComputeContactCentroid(const std::vector<TouchContact>& contacts) {
    if (contacts.empty()) {
        return {};
    }
    double sx = 0.0;
    double sy = 0.0;
    for (const auto& c : contacts) {
        sx += c.x;
        sy += c.y;
    }
    return {
        static_cast<float>(sx / static_cast<double>(contacts.size())),
        static_cast<float>(sy / static_cast<double>(contacts.size()))
    };
}

float ComputeContactSpread(const std::vector<TouchContact>& contacts, const Point2D& centroid) {
    if (contacts.size() < 2) {
        return 0.0f;
    }
    double sum = 0.0;
    for (const auto& c : contacts) {
        sum += static_cast<double>(Distance({c.x, c.y}, centroid));
    }
    return static_cast<float>(sum / static_cast<double>(contacts.size()));
}

std::vector<Point2D> ResamplePoints(const std::vector<Point2D>& input, int n) {
    if (input.empty() || n <= 1) {
        return {};
    }
    if (input.size() == 1) {
        return std::vector<Point2D>(static_cast<size_t>(n), input.front());
    }

    const float totalLen = ComputePathLength(input);
    if (totalLen <= 1e-6f) {
        return std::vector<Point2D>(static_cast<size_t>(n), input.front());
    }

    const float interval = totalLen / static_cast<float>(n - 1);
    std::vector<Point2D> out;
    out.reserve(static_cast<size_t>(n));
    out.push_back(input.front());

    Point2D prev = input.front();
    size_t i = 1;
    float accum = 0.0f;
    while (i < input.size() && static_cast<int>(out.size()) < n) {
        const Point2D cur = input[i];
        const float d = Distance(prev, cur);
        if (d <= 1e-7f) {
            prev = cur;
            ++i;
            continue;
        }
        if ((accum + d) >= interval) {
            const float t = (interval - accum) / d;
            Point2D q{
                prev.x + t * (cur.x - prev.x),
                prev.y + t * (cur.y - prev.y)
            };
            out.push_back(q);
            prev = q;
            accum = 0.0f;
        } else {
            accum += d;
            prev = cur;
            ++i;
        }
    }

    while (static_cast<int>(out.size()) < n) {
        out.push_back(input.back());
    }
    if (static_cast<int>(out.size()) > n) {
        out.resize(static_cast<size_t>(n));
    }
    return out;
}

float PathDistanceRotated(const std::vector<Point2D>& a,
                          const std::vector<Point2D>& b,
                          float angleRad) {
    if (a.size() != b.size() || a.empty()) {
        return std::numeric_limits<float>::max();
    }
    const float cosA = std::cos(angleRad);
    const float sinA = std::sin(angleRad);
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        const float rx = a[i].x * cosA - a[i].y * sinA;
        const float ry = a[i].x * sinA + a[i].y * cosA;
        const float dx = rx - b[i].x;
        const float dy = ry - b[i].y;
        sum += std::sqrt(dx * dx + dy * dy);
    }
    return static_cast<float>(sum / static_cast<double>(a.size()));
}

float TangentDirectionSimilarityRotated(const std::vector<Point2D>& a,
                                        const std::vector<Point2D>& b,
                                        float angleRad) {
    if (a.size() != b.size() || a.size() < 2) {
        return 0.0f;
    }
    const size_t segCount = a.size() - 1;
    const float cosA = std::cos(angleRad);
    const float sinA = std::sin(angleRad);

    struct UnitTan {
        float x = 0.0f;
        float y = 0.0f;
        bool valid = false;
    };

    if (segCount > kResampleCount) {
        return 0.0f;
    }
    std::array<UnitTan, kResampleCount> tanA{};
    std::array<UnitTan, kResampleCount> tanB{};
    for (size_t i = 0; i < segCount; ++i) {
        const size_t step = (i + 2 < a.size()) ? 2 : 1;
        const float ax = a[i + step].x - a[i].x;
        const float ay = a[i + step].y - a[i].y;
        const float lenA = std::sqrt(ax * ax + ay * ay);
        if (lenA > 1e-6f) {
            const float nax = ax / lenA;
            const float nay = ay / lenA;
            tanA[i].x = nax * cosA - nay * sinA;
            tanA[i].y = nax * sinA + nay * cosA;
            tanA[i].valid = true;
        }

        const float bx = b[i + step].x - b[i].x;
        const float by = b[i + step].y - b[i].y;
        const float lenB = std::sqrt(bx * bx + by * by);
        if (lenB > 1e-6f) {
            tanB[i].x = bx / lenB;
            tanB[i].y = by / lenB;
            tanB[i].valid = true;
        }
    }

    constexpr size_t kWindow = 3;
    double sumDot = 0.0;
    int validSegs = 0;
    for (size_t i = 0; i < segCount; ++i) {
        if (!tanA[i].valid) {
            continue;
        }
        const size_t lo = (i > kWindow) ? (i - kWindow) : 0;
        const size_t hi = std::min(segCount - 1, i + kWindow);
        bool foundValidB = false;
        float bestDot2 = 0.0f;
        for (size_t j = lo; j <= hi; ++j) {
            if (!tanB[j].valid) {
                continue;
            }
            foundValidB = true;
            const float clampedDot = std::max(0.0f, tanA[i].x * tanB[j].x + tanA[i].y * tanB[j].y);
            const float dot2 = clampedDot * clampedDot;
            if (dot2 > bestDot2) {
                bestDot2 = dot2;
            }
        }
        if (foundValidB) {
            sumDot += static_cast<double>(bestDot2);
            ++validSegs;
        }
    }
    if (validSegs == 0) {
        return 0.0f;
    }
    return std::clamp(static_cast<float>(sumDot / static_cast<double>(validSegs)), 0.0f, 1.0f);
}

std::wstring FormatScore(float score) {
    wchar_t buf[32] = {};
    swprintf_s(buf, L"%.2f", static_cast<double>(score));
    return buf;
}

} // namespace

float ComputePathLength(const std::vector<Point2D>& pts) {
    if (pts.size() < 2) {
        return 0.0f;
    }
    float total = 0.0f;
    for (size_t i = 1; i < pts.size(); ++i) {
        total += Distance(pts[i - 1], pts[i]);
    }
    return total;
}

void ComputeBoundingBox(const std::vector<Point2D>& pts,
                        float& minX,
                        float& maxX,
                        float& minY,
                        float& maxY) {
    if (pts.empty()) {
        minX = maxX = minY = maxY = 0.0f;
        return;
    }
    minX = maxX = pts.front().x;
    minY = maxY = pts.front().y;
    for (const auto& p : pts) {
        if (p.x < minX) minX = p.x;
        if (p.x > maxX) maxX = p.x;
        if (p.y < minY) minY = p.y;
        if (p.y > maxY) maxY = p.y;
    }
}

float ComputeAspectRatio(const std::vector<Point2D>& pts) {
    float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
    ComputeBoundingBox(pts, minX, maxX, minY, maxY);
    const float w = maxX - minX;
    const float h = maxY - minY;
    const float maxDim = std::max(w, h);
    const float minDim = std::min(w, h);
    if (maxDim <= 1e-6f) {
        return 0.0f;
    }
    return minDim / maxDim;
}

std::vector<Point2D> NormalizeTemplate(const std::vector<Point2D>& pts) {
    if (pts.size() < 2) {
        return {};
    }
    std::vector<Point2D> resampled = ResamplePoints(pts, kResampleCount);
    if (resampled.empty()) {
        return {};
    }

    const Point2D c = ComputeCentroid(resampled);
    for (auto& p : resampled) {
        p.x -= c.x;
        p.y -= c.y;
    }

    float minX = 0.0f, maxX = 0.0f, minY = 0.0f, maxY = 0.0f;
    ComputeBoundingBox(resampled, minX, maxX, minY, maxY);
    const float maxDim = std::max(maxX - minX, maxY - minY);
    if (maxDim <= 1e-6f) {
        return {};
    }

    // Uniform scaling preserves aspect ratio so vertical scrolls never turn into fake 2D shapes.
    const float invScale = 1.0f / maxDim;
    for (auto& p : resampled) {
        p.x *= invScale;
        p.y *= invScale;
    }
    return resampled;
}

std::vector<Point2D> GetBuiltinShapeRaw(BuiltinShapeType shape, bool reversed) {
    std::vector<Point2D> pts;
    switch (shape) {
    case BuiltinShapeType::ShapeS: {
        // Classic handwritten 'S' starting at top-right, curving left, right, then bottom-left.
        // Screen coordinates: +Y is down.
        pts = {
            {0.82f, 0.14f}, {0.65f, 0.05f}, {0.42f, 0.04f}, {0.22f, 0.12f},
            {0.15f, 0.25f}, {0.20f, 0.38f}, {0.36f, 0.46f}, {0.58f, 0.52f},
            {0.77f, 0.60f}, {0.85f, 0.74f}, {0.79f, 0.87f}, {0.60f, 0.95f},
            {0.37f, 0.96f}, {0.18f, 0.88f}
        };
        break;
    }
    case BuiltinShapeType::ShapeZ: {
        pts = {
            {0.14f, 0.12f}, {0.86f, 0.12f},
            {0.14f, 0.88f}, {0.86f, 0.88f}
        };
        break;
    }
    case BuiltinShapeType::ShapeL: {
        pts = {
            {0.20f, 0.10f}, {0.20f, 0.88f}, {0.82f, 0.88f}
        };
        break;
    }
    case BuiltinShapeType::ShapeO: {
        // Clockwise circle starting at top (12 o'clock)
        constexpr int kSegments = 36;
        pts.reserve(kSegments + 1);
        for (int i = 0; i <= kSegments; ++i) {
            const float angle = -kPi * 0.5f + (2.0f * kPi * static_cast<float>(i)) / static_cast<float>(kSegments);
            pts.push_back({0.5f + 0.42f * std::cos(angle), 0.5f + 0.42f * std::sin(angle)});
        }
        break;
    }
    case BuiltinShapeType::ShapeV: {
        pts = {
            {0.12f, 0.15f}, {0.50f, 0.88f}, {0.88f, 0.15f}
        };
        break;
    }
    case BuiltinShapeType::ShapeC: {
        // Counter-clockwise 280 deg arc starting top-right (-40 deg) through left (-180 deg) to bottom-right (-320 deg)
        constexpr int kSegments = 28;
        constexpr float kStartRad = -40.0f * kDegToRad;
        constexpr float kSweepRad = -280.0f * kDegToRad;
        pts.reserve(kSegments + 1);
        for (int i = 0; i <= kSegments; ++i) {
            const float angle = kStartRad + (kSweepRad * static_cast<float>(i)) / static_cast<float>(kSegments);
            pts.push_back({0.5f + 0.42f * std::cos(angle), 0.5f + 0.42f * std::sin(angle)});
        }
        break;
    }
    case BuiltinShapeType::ShapeW: {
        pts = {
            {0.08f, 0.18f}, {0.29f, 0.86f}, {0.50f, 0.34f}, {0.71f, 0.86f}, {0.92f, 0.18f}
        };
        break;
    }
    case BuiltinShapeType::ChevronRight: {
        pts = {
            {0.0f, 0.0f}, {0.88f, 0.42f}, {0.0f, 0.84f}
        };
        break;
    }
    case BuiltinShapeType::ChevronLeft: {
        pts = {
            {0.88f, 0.0f}, {0.0f, 0.42f}, {0.88f, 0.84f}
        };
        break;
    }
    case BuiltinShapeType::Caret: {
        pts = {
            {0.0f, 0.90f}, {0.50f, 0.0f}, {1.0f, 0.90f}
        };
        break;
    }
    case BuiltinShapeType::ShapeM: {
        pts = {
            {0.0f, 1.0f}, {0.0f, 0.0f}, {0.50f, 0.58f}, {1.0f, 0.0f}, {1.0f, 1.0f}
        };
        break;
    }
    }
    if (reversed && IsBuiltinShapeReversible(shape)) {
        std::reverse(pts.begin(), pts.end());
    }
    return pts;
}

bool IsBuiltinShapeReversible(BuiltinShapeType shape) {
    switch (shape) {
    case BuiltinShapeType::ShapeS:
    case BuiltinShapeType::ShapeZ:
    case BuiltinShapeType::ShapeL:
    case BuiltinShapeType::ShapeV:
    case BuiltinShapeType::ShapeC:
    case BuiltinShapeType::ShapeW:
    case BuiltinShapeType::ShapeM:
        return true;
    case BuiltinShapeType::ShapeO:
    case BuiltinShapeType::ChevronRight:
    case BuiltinShapeType::ChevronLeft:
    case BuiltinShapeType::Caret:
        return false;
    }
    return false;
}

const std::vector<Point2D>& GetBuiltinShapeNormalized(BuiltinShapeType shape) {
    static const std::array<std::vector<Point2D>, kBuiltinShapeCount> kTemplates = {
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeS)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeZ)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeL)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeO)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeV)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeC)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeW)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ChevronRight)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ChevronLeft)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::Caret)),
        NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeM)),
    };
    const size_t idx = std::min<size_t>(static_cast<size_t>(shape), kTemplates.size() - 1);
    return kTemplates[idx];
}

const std::vector<std::vector<Point2D>>& GetBuiltinShapeVariants(BuiltinShapeType shape, bool reversed) {
    auto buildVariants = []() -> std::array<std::vector<std::vector<Point2D>>, kBuiltinShapeCount> {
        std::array<std::vector<std::vector<Point2D>>, kBuiltinShapeCount> all;

        auto makeCircle = [](float startDeg, bool clockwise) {
            constexpr int kSegments = 36;
            const float startRad = startDeg * kDegToRad;
            const float sweepRad = (clockwise ? 2.0f : -2.0f) * kPi;
            std::vector<Point2D> pts;
            pts.reserve(kSegments + 1);
            for (int i = 0; i <= kSegments; ++i) {
                const float angle = startRad + (sweepRad * static_cast<float>(i)) / static_cast<float>(kSegments);
                pts.push_back({0.5f + 0.42f * std::cos(angle), 0.5f + 0.42f * std::sin(angle)});
            }
            return NormalizeTemplate(pts);
        };

        auto makeArcC = [](float startDeg, float sweepDeg) {
            constexpr int kSegments = 28;
            const float startRad = startDeg * kDegToRad;
            const float sweepRad = sweepDeg * kDegToRad;
            std::vector<Point2D> pts;
            pts.reserve(kSegments + 1);
            for (int i = 0; i <= kSegments; ++i) {
                const float angle = startRad + (sweepRad * static_cast<float>(i)) / static_cast<float>(kSegments);
                pts.push_back({0.5f + 0.42f * std::cos(angle), 0.5f + 0.42f * std::sin(angle)});
            }
            return NormalizeTemplate(pts);
        };

        // ShapeS: 2 variants (standard + slightly wider/looser)
        all[static_cast<size_t>(BuiltinShapeType::ShapeS)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeS)),
            NormalizeTemplate({
                {0.86f, 0.16f}, {0.68f, 0.06f}, {0.42f, 0.05f}, {0.18f, 0.14f},
                {0.10f, 0.28f}, {0.18f, 0.42f}, {0.40f, 0.49f}, {0.64f, 0.55f},
                {0.84f, 0.64f}, {0.90f, 0.78f}, {0.80f, 0.90f}, {0.58f, 0.96f},
                {0.34f, 0.95f}, {0.14f, 0.85f}
            })
        };

        // ShapeZ: 3 variants (standard + compact/narrow + wide)
        all[static_cast<size_t>(BuiltinShapeType::ShapeZ)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeZ)),
            NormalizeTemplate({
                {0.24f, 0.08f}, {0.76f, 0.08f},
                {0.24f, 0.92f}, {0.76f, 0.92f}
            }),
            NormalizeTemplate({
                {0.08f, 0.20f}, {0.92f, 0.20f},
                {0.08f, 0.80f}, {0.92f, 0.80f}
            })
        };

        // ShapeL: 1 crisp variant (keeps V vs L cleanly separated)
        all[static_cast<size_t>(BuiltinShapeType::ShapeL)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeL))
        };

        // ShapeO: 8 variants (CW & CCW starting at -90, 0, 90, 180 deg)
        auto& oVars = all[static_cast<size_t>(BuiltinShapeType::ShapeO)];
        const float startAngles[4] = {-90.0f, 0.0f, 90.0f, 180.0f};
        for (float ang : startAngles) {
            oVars.push_back(makeCircle(ang, true));
            oVars.push_back(makeCircle(ang, false));
        }

        // ShapeV: 1 crisp variant (keeps V vs L cleanly separated)
        all[static_cast<size_t>(BuiltinShapeType::ShapeV)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeV))
        };

        // ShapeC: 2 variants (270 deg and 210 deg open arcs)
        all[static_cast<size_t>(BuiltinShapeType::ShapeC)] = {
            makeArcC(-45.0f, -270.0f),
            makeArcC(-75.0f, -210.0f)
        };

        // ShapeW: 3 variants (standard + lower-middle-peak + rounded-bottom handwritten)
        all[static_cast<size_t>(BuiltinShapeType::ShapeW)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeW)),
            NormalizeTemplate({
                {0.08f, 0.18f}, {0.29f, 0.86f}, {0.50f, 0.52f}, {0.71f, 0.86f}, {0.92f, 0.18f}
            }),
            NormalizeTemplate({
                {0.08f, 0.18f}, {0.16f, 0.60f}, {0.25f, 0.84f}, {0.33f, 0.84f},
                {0.42f, 0.58f}, {0.50f, 0.42f}, {0.58f, 0.58f}, {0.67f, 0.84f},
                {0.75f, 0.84f}, {0.84f, 0.60f}, {0.92f, 0.18f}
            })
        };

        // ChevronRight (>): 1 crisp acute variant (keeps < / > cleanly separated from L and C)
        all[static_cast<size_t>(BuiltinShapeType::ChevronRight)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ChevronRight))
        };

        // ChevronLeft (<): 1 crisp acute variant (keeps < / > cleanly separated from L and C)
        all[static_cast<size_t>(BuiltinShapeType::ChevronLeft)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ChevronLeft))
        };

        // Caret (^): 3 variants (standard + medium-wide handwritten + narrower)
        all[static_cast<size_t>(BuiltinShapeType::Caret)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::Caret)),
            NormalizeTemplate({{0.0f, 0.58f}, {0.50f, 0.0f}, {1.0f, 0.58f}}),
            NormalizeTemplate({{0.0f, 1.0f}, {0.38f, 0.0f}, {0.76f, 1.0f}})
        };

        // ShapeM: 3 variants (standard + slanted + rounded)
        all[static_cast<size_t>(BuiltinShapeType::ShapeM)] = {
            NormalizeTemplate(GetBuiltinShapeRaw(BuiltinShapeType::ShapeM)),
            NormalizeTemplate({
                {0.0f, 1.0f}, {0.15f, 0.0f}, {0.50f, 0.55f}, {0.85f, 0.0f}, {1.0f, 1.0f}
            }),
            NormalizeTemplate({
                {0.0f, 1.0f}, {0.05f, 0.12f}, {0.18f, 0.0f}, {0.36f, 0.32f},
                {0.50f, 0.56f}, {0.64f, 0.32f}, {0.82f, 0.0f}, {0.95f, 0.12f}, {1.0f, 1.0f}
            })
        };

        return all;
    };

    auto buildReversed = [](const std::array<std::vector<std::vector<Point2D>>, kBuiltinShapeCount>& fwd) {
        std::array<std::vector<std::vector<Point2D>>, kBuiltinShapeCount> rev = fwd;
        for (int i = 0; i < kBuiltinShapeCount; ++i) {
            if (!IsBuiltinShapeReversible(static_cast<BuiltinShapeType>(i))) {
                continue;
            }
            for (auto& variant : rev[static_cast<size_t>(i)]) {
                std::reverse(variant.begin(), variant.end());
            }
        }
        return rev;
    };

    static const auto kVariants = buildVariants();
    static const auto kRevVariants = buildReversed(kVariants);
    const size_t idx = std::min<size_t>(static_cast<size_t>(shape), kVariants.size() - 1);
    if (reversed && IsBuiltinShapeReversible(shape)) {
        return kRevVariants[idx];
    }
    return kVariants[idx];
}

float MatchShapeScore(const std::vector<Point2D>& candidateNorm,
                      const std::vector<Point2D>& templateNorm,
                      bool is2DShapeGuard,
                      float candidateAspectRatio) {
    if (candidateNorm.size() != templateNorm.size() || candidateNorm.empty()) {
        return 0.0f;
    }

    if (is2DShapeGuard) {
        const float tplAspect = ComputeAspectRatio(templateNorm);
        if (tplAspect >= kTemplate2DAspectThreshold && candidateAspectRatio < kCandidate2DAspectThreshold) {
            return 0.0f;
        }
        // Closed-loop guard: prevent open arcs (such as 'C') from matching closed loops (such as 'O'),
        // while tolerating slightly unclosed or overlapping handwritten circles (gap up to ~60 deg).
        const float tplEndDist = Distance(templateNorm.front(), templateNorm.back());
        const float candEndDist = Distance(candidateNorm.front(), candidateNorm.back());
        if (tplEndDist <= 0.12f && candEndDist >= 0.52f) {
            return 0.0f;
        }
    }

    // Golden-section search strictly within [-20 deg, +20 deg]
    float a = -kMaxAngleRad;
    float b = kMaxAngleRad;
    constexpr float kThreshold = 1.0f * kDegToRad;

    float x1 = kGoldenRatio * a + (1.0f - kGoldenRatio) * b;
    float f1 = PathDistanceRotated(candidateNorm, templateNorm, x1);
    float x2 = (1.0f - kGoldenRatio) * a + kGoldenRatio * b;
    float f2 = PathDistanceRotated(candidateNorm, templateNorm, x2);

    while (std::fabs(b - a) > kThreshold) {
        if (f1 < f2) {
            b = x2;
            x2 = x1;
            f2 = f1;
            x1 = kGoldenRatio * a + (1.0f - kGoldenRatio) * b;
            f1 = PathDistanceRotated(candidateNorm, templateNorm, x1);
        } else {
            a = x1;
            x1 = x2;
            f1 = f2;
            x2 = (1.0f - kGoldenRatio) * a + kGoldenRatio * b;
            f2 = PathDistanceRotated(candidateNorm, templateNorm, x2);
        }
    }

    const float bestAngle = (f1 < f2) ? x1 : x2;
    const float bestDist = std::min(f1, f2);
    const float posScore = std::clamp(1.0f - (bestDist / kHalfDiagonalUnit), 0.0f, 1.0f);
    const float dirScore = TangentDirectionSimilarityRotated(candidateNorm, templateNorm, bestAngle);
    return std::clamp(posScore * dirScore, 0.0f, 1.0f);
}

bool ClassifyDirection(const std::vector<Point2D>& stroke,
                       DirectionType& outDir,
                       float& outStraightness,
                       float& outNetDist) {
    outStraightness = 0.0f;
    outNetDist = 0.0f;
    if (stroke.size() < 2) {
        return false;
    }

    const float totalLen = ComputePathLength(stroke);
    if (totalLen < kMinStrokePathLen) {
        return false;
    }

    const float dx = stroke.back().x - stroke.front().x;
    const float dy = stroke.back().y - stroke.front().y;
    outNetDist = std::sqrt(dx * dx + dy * dy);
    outStraightness = outNetDist / totalLen;

    if (outNetDist < kMinDirectionNetDist || outStraightness < kMinDirectionStraightness) {
        return false;
    }

    // Reject peaked/arched 2D shapes (such as flat handwritten '^' or 'V') whose midpoint bends far off the chord.
    const float ux = dx / outNetDist;
    const float uy = dy / outNetDist;
    float maxPerpDist = 0.0f;
    for (const auto& p : stroke) {
        const float vx = p.x - stroke.front().x;
        const float vy = p.y - stroke.front().y;
        const float perp = std::fabs(vx * uy - vy * ux);
        if (perp > maxPerpDist) {
            maxPerpDist = perp;
        }
    }
    if ((maxPerpDist / outNetDist) > 0.22f) {
        return false;
    }

    const float angleDeg = std::atan2(dy, dx) * (180.0f / kPi);
    const float absDeg = std::fabs(angleDeg);

    // 8-direction angular sectors with a 4-degree deadzone buffer between cardinal and diagonal:
    // Cardinal: +/-24 deg around 0 / 90 / 180 / -90 deg
    // Diagonal: +/-17 deg around +/-45 / +/-135 deg (28..62 deg and 118..152 deg)
    if (absDeg <= 24.0f) {
        outDir = DirectionType::Right;
        return true;
    }
    if (absDeg >= 156.0f) {
        outDir = DirectionType::Left;
        return true;
    }
    if (angleDeg >= 66.0f && angleDeg <= 114.0f) {
        outDir = DirectionType::Down;
        return true;
    }
    if (angleDeg <= -66.0f && angleDeg >= -114.0f) {
        outDir = DirectionType::Up;
        return true;
    }
    if (angleDeg >= 28.0f && angleDeg <= 62.0f) {
        outDir = DirectionType::DownRight;
        return true;
    }
    if (angleDeg >= 118.0f && angleDeg <= 152.0f) {
        outDir = DirectionType::DownLeft;
        return true;
    }
    if (angleDeg <= -28.0f && angleDeg >= -62.0f) {
        outDir = DirectionType::UpRight;
        return true;
    }
    if (angleDeg <= -118.0f && angleDeg >= -152.0f) {
        outDir = DirectionType::UpLeft;
        return true;
    }
    return false;
}

std::wstring TriggerChannelDisplayName(TriggerChannel ch) {
    switch (ch) {
    case TriggerChannel::None: return L"免按直触";
    case TriggerChannel::Green: return L"按住绿键";
    case TriggerChannel::Yellow: return L"按住黄键";
    case TriggerChannel::Red: return L"按住红键";
    }
    return L"免按直触";
}

std::wstring TriggerChannelShortBadge(TriggerChannel ch) {
    switch (ch) {
    case TriggerChannel::None: return L"";
    case TriggerChannel::Green: return L"[绿]";
    case TriggerChannel::Yellow: return L"[黄]";
    case TriggerChannel::Red: return L"[红]";
    }
    return L"";
}

std::wstring DirectionDisplayName(DirectionType dir) {
    switch (dir) {
    case DirectionType::Up: return L"上滑";
    case DirectionType::Down: return L"下滑";
    case DirectionType::Left: return L"左滑";
    case DirectionType::Right: return L"右滑";
    case DirectionType::UpLeft: return L"左上滑 (↖)";
    case DirectionType::UpRight: return L"右上滑 (↗)";
    case DirectionType::DownLeft: return L"左下滑 (↙)";
    case DirectionType::DownRight: return L"右下滑 (↘)";
    }
    return L"未知方向";
}

std::wstring BuiltinShapeDisplayName(BuiltinShapeType shape, bool reversed) {
    const bool useRev = reversed && IsBuiltinShapeReversible(shape);
    const wchar_t* prefix = useRev ? L"反画 " : L"画 ";
    switch (shape) {
    case BuiltinShapeType::ShapeS: return std::wstring(prefix) + L"S";
    case BuiltinShapeType::ShapeZ: return std::wstring(prefix) + L"Z";
    case BuiltinShapeType::ShapeL: return std::wstring(prefix) + L"L";
    case BuiltinShapeType::ShapeO: return L"画 O";
    case BuiltinShapeType::ShapeV: return std::wstring(prefix) + L"V";
    case BuiltinShapeType::ShapeC: return std::wstring(prefix) + L"C";
    case BuiltinShapeType::ShapeW: return std::wstring(prefix) + L"W";
    case BuiltinShapeType::ChevronRight: return L"画 右尖角(>)";
    case BuiltinShapeType::ChevronLeft: return L"画 左尖角(<)";
    case BuiltinShapeType::Caret: return L"画 ^";
    case BuiltinShapeType::ShapeM: return std::wstring(prefix) + L"M";
    }
    return L"未知图形";
}

std::wstring RuleGestureDisplayText(const GestureRule& rule, bool includeChannelBadge) {
    std::wostringstream oss;
    if (includeChannelBadge) {
        const std::wstring badge = TriggerChannelShortBadge(rule.triggerChannel);
        if (!badge.empty()) {
            oss << badge << L" ";
        }
    }
    oss << rule.fingerCount << L"指 ";
    switch (rule.kind) {
    case GestureKind::Direction:
        oss << DirectionDisplayName(rule.direction);
        break;
    case GestureKind::BuiltinShape:
        oss << BuiltinShapeDisplayName(rule.builtinShape, rule.reverseShape);
        break;
    case GestureKind::CustomShape:
        oss << L"自定义图形";
        break;
    case GestureKind::Tap:
        oss << L"单击";
        break;
    case GestureKind::DoubleTap:
        oss << L"双击";
        break;
    }
    return oss.str();
}

void MultiTouchStrokeTracker::Reset() {
    active_ = false;
    frozen_ = false;
    peakFingerCount_ = 0;
    screenAspect_ = 1.0f;
    startTimeMs_ = 0;
    lastFrameMs_ = 0;
    lastSignificantMoveMs_ = 0;
    freezeStartMs_ = 0;
    startSpread_ = 0.0f;
    maxSpreadDelta_ = 0.0f;
    stroke_.clear();
    strokeTimestamps_.clear();
    lastContacts_.clear();
}

bool MultiTouchStrokeTracker::EmitIfValid(uint64_t liftTimestampMs, CompletedStroke& outCompleted) {
    const uint64_t duration = (lastFrameMs_ >= startTimeMs_) ? (lastFrameMs_ - startTimeMs_) : 0;
    const float pathLen = ComputePathLength(stroke_);

    uint64_t endHoldMs = 0;
    if (stroke_.size() >= 2 && strokeTimestamps_.size() == stroke_.size()) {
        const Point2D& endPt = stroke_.back();
        uint64_t holdStartTs = strokeTimestamps_.back();
        for (size_t i = stroke_.size(); i > 0; --i) {
            if (Distance(stroke_[i - 1], endPt) <= 0.015f) {
                holdStartTs = strokeTimestamps_[i - 1];
            } else {
                break;
            }
        }
        const uint64_t sampleHold = (lastFrameMs_ >= holdStartTs) ? (lastFrameMs_ - holdStartTs) : 0;
        const uint64_t liftGap = (liftTimestampMs >= lastSignificantMoveMs_) ? (liftTimestampMs - lastSignificantMoveMs_) : 0;
        endHoldMs = std::max(sampleHold, liftGap);
    }

    const bool validMulti = (peakFingerCount_ >= 2 &&
                             stroke_.size() >= 2 &&
                             duration >= kMinDurationMs &&
                             pathLen >= kMinStrokePathLen);
    const bool validSingle = (peakFingerCount_ == 1 &&
                              allowSingleFingerAnywhere_ &&
                              stroke_.size() >= 2 &&
                              duration >= kMinSingleChannelDurationMs &&
                              pathLen >= kMinStrokePathLen);

    if (validMulti || validSingle) {
        outCompleted = {};
        outCompleted.fingerCount = peakFingerCount_;
        outCompleted.durationMs = duration;
        outCompleted.endHoldMs = endHoldMs;
        outCompleted.screenAspect = screenAspect_;
        outCompleted.isTap = false;
        outCompleted.tapCount = 0;
        outCompleted.points = std::move(stroke_);
        Reset();
        return true;
    }

    // Check for clean tap (tiny excursion, short duration, no pinch spread change).
    const bool tapFingerEligible = (peakFingerCount_ >= 2) ||
                                   (peakFingerCount_ == 1 && allowSingleFingerAnywhere_);
    if (tapFingerEligible && !stroke_.empty() && pathLen < kMinStrokePathLen &&
        duration <= kTapMaxDurationMs && maxSpreadDelta_ <= kTapMaxSpreadDelta) {
        float maxMove = 0.0f;
        const Point2D& origin = stroke_.front();
        for (const auto& p : stroke_) {
            const float d = Distance(origin, p);
            if (d > maxMove) maxMove = d;
        }
        if (maxMove <= kTapMaxExcursion) {
            outCompleted = {};
            outCompleted.fingerCount = peakFingerCount_;
            outCompleted.durationMs = duration;
            outCompleted.endHoldMs = endHoldMs;
            outCompleted.screenAspect = screenAspect_;
            outCompleted.isTap = true;
            outCompleted.tapCount = 1;
            outCompleted.points = {stroke_.back()};
            Reset();
            return true;
        }
    }

    Reset();
    return false;
}

bool MultiTouchStrokeTracker::PushFrame(const TouchFrame& frame, CompletedStroke& outCompleted) {
    const int count = static_cast<int>(frame.contacts.size());
    lastContacts_ = frame.contacts;

    if (count == 0) {
        if (!active_) {
            return false;
        }
        return EmitIfValid(frame.timestampMs, outCompleted);
    }

    const Point2D centroid = ComputeContactCentroid(frame.contacts);

    if (!active_) {
        active_ = true;
        frozen_ = false;
        peakFingerCount_ = count;
        screenAspect_ = (frame.aspectRatio > 0.1f) ? frame.aspectRatio : 1.0f;
        startTimeMs_ = frame.timestampMs;
        lastFrameMs_ = frame.timestampMs;
        lastSignificantMoveMs_ = frame.timestampMs;
        startSpread_ = ComputeContactSpread(frame.contacts, centroid);
        maxSpreadDelta_ = 0.0f;
        stroke_.clear();
        strokeTimestamps_.clear();

        // Keep active_=true even for direct-touch 1-finger contacts so an async 2nd finger can promote cleanly.
        if (count >= 2 || allowSingleFingerAnywhere_) {
            stroke_.push_back(centroid);
            strokeTimestamps_.push_back(frame.timestampMs);
        }
        return false;
    }

    lastFrameMs_ = frame.timestampMs;

    if (count > peakFingerCount_) {
        // Asynchronous landing: restart centroid tracking at the new peak finger count
        // so 1-finger lead-in never pollutes a 2/3/4-finger stroke.
        peakFingerCount_ = count;
        frozen_ = false;
        if (frame.aspectRatio > 0.1f) {
            screenAspect_ = frame.aspectRatio;
        }
        startTimeMs_ = frame.timestampMs;
        lastSignificantMoveMs_ = frame.timestampMs;
        startSpread_ = ComputeContactSpread(frame.contacts, centroid);
        maxSpreadDelta_ = 0.0f;
        stroke_.clear();
        strokeTimestamps_.clear();
        stroke_.push_back(centroid);
        strokeTimestamps_.push_back(frame.timestampMs);
        return false;
    }

    if (count < peakFingerCount_) {
        // Asynchronous lifting or brief contact flicker: freeze centroid recording.
        if (!frozen_) {
            frozen_ = true;
            freezeStartMs_ = frame.timestampMs;
        }
        return false;
    }

    if (frozen_) {
        // Recover from brief 3->2->3 contact flicker within 140ms so mid-stroke drops don't truncate shapes.
        if (frame.timestampMs >= freezeStartMs_ && (frame.timestampMs - freezeStartMs_) <= 140) {
            frozen_ = false;
        }
    }

    if (!frozen_) {
        if (peakFingerCount_ >= 2) {
            const float spread = ComputeContactSpread(frame.contacts, centroid);
            const float delta = std::fabs(spread - startSpread_);
            if (delta > maxSpreadDelta_) {
                maxSpreadDelta_ = delta;
            }
        }
        if (peakFingerCount_ == 1) {
            if (!allowSingleFingerAnywhere_) {
                return false;
            }
            if (stroke_.empty() || Distance(stroke_.back(), centroid) >= 0.004f) {
                if (!stroke_.empty() && Distance(stroke_.back(), centroid) >= 0.008f) {
                    lastSignificantMoveMs_ = frame.timestampMs;
                }
                stroke_.push_back(centroid);
                strokeTimestamps_.push_back(frame.timestampMs);
            }
        } else {
            if (stroke_.empty() || Distance(stroke_.back(), centroid) >= 0.002f) {
                if (!stroke_.empty() && Distance(stroke_.back(), centroid) >= 0.008f) {
                    lastSignificantMoveMs_ = frame.timestampMs;
                }
                stroke_.push_back(centroid);
                strokeTimestamps_.push_back(frame.timestampMs);
            }
        }
    }
    return false;
}

bool MultiTouchStrokeTracker::ForceFinish(uint64_t timestampMs, CompletedStroke& outCompleted) {
    if (!active_) {
        return false;
    }
    return EmitIfValid(timestampMs, outCompleted);
}

bool MultiTouchStrokeTracker::OnTimeout(uint64_t nowMs, CompletedStroke& outCompleted) {
    if (!active_) {
        return false;
    }
    const uint64_t timeoutMs = (peakFingerCount_ == 1 && allowSingleFingerAnywhere_)
        ? kChannelSingleTimeoutMs
        : kMultiFingerTimeoutMs;
    if (nowMs >= lastFrameMs_ && (nowMs - lastFrameMs_) > timeoutMs) {
        return EmitIfValid(nowMs, outCompleted);
    }
    return false;
}

RecognitionResult EvaluateCompletedStroke(const CompletedStroke& stroke,
                                          const std::wstring& foregroundExeLower,
                                          const std::vector<GestureRule>& rules,
                                          float minScore,
                                          bool computeDiagnosticHint) {
    const int fingerCount = stroke.fingerCount;
    const std::vector<Point2D>& points = stroke.points;

    RecognitionResult result;
    result.fingerCount = fingerCount;
    result.stroke = points;

    const int minFingers = (stroke.triggerChannel == TriggerChannel::None) ? 2 : 1;
    const std::wstring chBadge = TriggerChannelShortBadge(stroke.triggerChannel);
    const std::wstring chPrefix = chBadge.empty() ? L"" : (chBadge + L" ");

    if (fingerCount < minFingers || points.empty()) {
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 操作过短";
        return result;
    }

    const std::wstring fgLower = ToLowerAscii(foregroundExeLower);

    if (stroke.isTap) {
        const GestureKind targetTapKind = (stroke.tapCount >= 2) ? GestureKind::DoubleTap : GestureKind::Tap;
        auto matchTapRules = [&](bool appSpecificTier, int& bestIdx, std::wstring& bestLabel) {
            bestIdx = -1;
            bestLabel.clear();
            for (size_t i = 0; i < rules.size(); ++i) {
                const auto& rule = rules[i];
                if (!rule.enabled || rule.fingerCount != fingerCount ||
                    rule.triggerChannel != stroke.triggerChannel ||
                    rule.kind != targetTapKind) {
                    continue;
                }
                const bool isAppRule = !rule.targetProcess.empty();
                if (isAppRule != appSpecificTier) {
                    continue;
                }
                if (isAppRule && ToLowerAscii(rule.targetProcess) != fgLower) {
                    continue;
                }
                bestIdx = static_cast<int>(i);
                bestLabel = RuleGestureDisplayText(rule);
                return;
            }
        };

        int bestIdx = -1;
        std::wstring bestLabel;
        matchTapRules(true, bestIdx, bestLabel);
        if (bestIdx < 0) {
            matchTapRules(false, bestIdx, bestLabel);
        }
        if (bestIdx >= 0) {
            result.matched = true;
            result.ruleIndex = bestIdx;
            result.score = 1.0f;
            result.detectedLabel = bestLabel;
            return result;
        }
        result.score = 1.0f;
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 " +
                               (targetTapKind == GestureKind::DoubleTap ? L"双击" : L"单击") +
                               L" - 未匹配规则";
        return result;
    }

    if (points.size() < 2) {
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 操作过短";
        return result;
    }

    const float pathLen = ComputePathLength(points);
    if (pathLen < kMinStrokePathLen) {
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 轻点/缩放 - 已忽略";
        return result;
    }

    DirectionType detectedDir = DirectionType::Down;
    float straightness = 0.0f;
    float netDist = 0.0f;
    const bool isDirection = ClassifyDirection(points, detectedDir, straightness, netDist);

    const std::vector<Point2D> candidateNorm = NormalizeTemplate(points);
    const float candidateAspect = ComputeAspectRatio(points);

    // Track best matching rule in two priority tiers: app-specific first, then global.
    auto matchRules = [&](bool appSpecificTier, int& bestIdx, float& bestScore, std::wstring& bestLabel) {
        bestIdx = -1;
        bestScore = -1.0f;
        bestLabel.clear();

        for (size_t i = 0; i < rules.size(); ++i) {
            const auto& rule = rules[i];
            if (!rule.enabled || rule.fingerCount != fingerCount ||
                rule.triggerChannel != stroke.triggerChannel) {
                continue;
            }
            const bool isAppRule = !rule.targetProcess.empty();
            if (isAppRule != appSpecificTier) {
                continue;
            }
            if (isAppRule && ToLowerAscii(rule.targetProcess) != fgLower) {
                continue;
            }

            float score = 0.0f;
            bool ok = false;

            if (rule.kind == GestureKind::Direction) {
                if (isDirection && detectedDir == rule.direction) {
                    ok = true;
                    score = std::clamp(straightness, 0.0f, 1.0f);
                }
            } else if (rule.kind == GestureKind::BuiltinShape) {
                // Very straight directional swipes (straightness >= 0.85) should not steal direction intent,
                // while peaked 2D shapes (rejected by ClassifyDirection) are always evaluated.
                if (!candidateNorm.empty() && (!isDirection || straightness < kHighStraightness)) {
                    const auto& variants = GetBuiltinShapeVariants(rule.builtinShape, rule.reverseShape);
                    for (const auto& tpl : variants) {
                        const float vScore = MatchShapeScore(candidateNorm, tpl, true, candidateAspect);
                        if (vScore > score) {
                            score = vScore;
                        }
                    }
                    if (score >= minScore) {
                        ok = true;
                    }
                }
            } else if (rule.kind == GestureKind::CustomShape) {
                if (!candidateNorm.empty() && rule.customPoints.size() >= 2) {
                    bool alreadyNorm = false;
                    if (rule.customPoints.size() == static_cast<size_t>(kResampleCount)) {
                        const Point2D c = ComputeCentroid(rule.customPoints);
                        float mnX = 0.0f, mxX = 0.0f, mnY = 0.0f, mxY = 0.0f;
                        ComputeBoundingBox(rule.customPoints, mnX, mxX, mnY, mxY);
                        const float maxDim = std::max(mxX - mnX, mxY - mnY);
                        alreadyNorm = (std::fabs(c.x) < 0.02f && std::fabs(c.y) < 0.02f &&
                                       std::fabs(maxDim - 1.0f) < 0.05f);
                    }
                    std::vector<Point2D> ownedTpl;
                    const std::vector<Point2D>& tpl = alreadyNorm
                        ? rule.customPoints
                        : (ownedTpl = NormalizeTemplate(rule.customPoints));
                    if (tpl.size() == candidateNorm.size()) {
                        const bool tplIs2D = ComputeAspectRatio(tpl) >= kTemplate2DAspectThreshold;
                        if (!tplIs2D || straightness < kHighStraightness) {
                            score = MatchShapeScore(candidateNorm, tpl, true, candidateAspect);
                            if (score >= minScore) {
                                ok = true;
                            }
                        }
                    }
                }
            }

            if (ok && score > bestScore) {
                bestScore = score;
                bestIdx = static_cast<int>(i);
                bestLabel = RuleGestureDisplayText(rule);
            }
        }
    };

    int bestIdx = -1;
    float bestScore = -1.0f;
    std::wstring bestLabel;

    matchRules(true, bestIdx, bestScore, bestLabel);
    if (bestIdx < 0) {
        matchRules(false, bestIdx, bestScore, bestLabel);
    }

    if (bestIdx >= 0) {
        result.matched = true;
        result.ruleIndex = bestIdx;
        result.score = bestScore;
        result.detectedLabel = bestLabel + L" (" + FormatScore(bestScore) + L")";
        return result;
    }

    // No rule matched: build helpful diagnostic description.
    if (isDirection) {
        result.score = straightness;
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 " +
                               DirectionDisplayName(detectedDir) + L" (" +
                               FormatScore(straightness) + L") - 未匹配规则";
        return result;
    }

    if (!computeDiagnosticHint) {
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 - 未匹配规则";
        return result;
    }

    float bestShapeScore = 0.0f;
    BuiltinShapeType bestShape = BuiltinShapeType::ShapeS;
    bool bestReversed = false;
    if (!candidateNorm.empty()) {
        for (int s = 0; s < kBuiltinShapeCount; ++s) {
            const auto st = static_cast<BuiltinShapeType>(s);
            for (int revIdx = 0; revIdx < 2; ++revIdx) {
                const bool rev = (revIdx == 1);
                if (rev && !IsBuiltinShapeReversible(st)) {
                    continue;
                }
                float sc = 0.0f;
                for (const auto& tpl : GetBuiltinShapeVariants(st, rev)) {
                    const float vSc = MatchShapeScore(candidateNorm, tpl, true, candidateAspect);
                    if (vSc > sc) {
                        sc = vSc;
                    }
                }
                if (sc > bestShapeScore) {
                    bestShapeScore = sc;
                    bestShape = st;
                    bestReversed = rev;
                }
            }
        }
    }

    result.score = bestShapeScore;
    if (bestShapeScore >= 0.60f) {
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 " +
                               BuiltinShapeDisplayName(bestShape, bestReversed) + L" (" +
                               FormatScore(bestShapeScore) + L") - 未匹配规则";
    } else {
        result.detectedLabel = chPrefix + std::to_wstring(fingerCount) + L"指 未知轨迹 (" +
                               FormatScore(bestShapeScore) + L") - 未匹配规则";
    }
    return result;
}

RecognitionResult EvaluateGesture(int fingerCount,
                                  const std::vector<Point2D>& stroke,
                                  const std::wstring& foregroundExeLower,
                                  const std::vector<GestureRule>& rules,
                                  float minScore,
                                  bool computeDiagnosticHint) {
    CompletedStroke cs;
    cs.fingerCount = fingerCount;
    cs.points = stroke;
    cs.screenAspect = 1.0f;
    return EvaluateCompletedStroke(cs, foregroundExeLower, rules, minScore, computeDiagnosticHint);
}

namespace {

constexpr float kArrowEngageStraightDist = 0.22f;
constexpr uint64_t kArrowEngageMinElapsedMs = 180;
constexpr float kArrowEngageHoldDist = 0.060f;
constexpr uint64_t kArrowEngageHoldMs = 190;
constexpr float kArrowMinDragStraightness = 0.90f;
constexpr float kArrowMinEngageStraightness = 0.88f;
constexpr float kArrowStepDist = 0.028f;
constexpr uint64_t kArrowHoldRepeatDelayMs = 240;
constexpr uint64_t kArrowHoldRepeatIntervalMs = 85;

bool TryClassifyCardinal(float dx, float dy, DirectionType& outDir) {
    const float angleDeg = std::atan2(dy, dx) * (180.0f / kPi);
    const float absDeg = std::fabs(angleDeg);
    if (absDeg <= 24.0f) {
        outDir = DirectionType::Right;
        return true;
    }
    if (absDeg >= 156.0f) {
        outDir = DirectionType::Left;
        return true;
    }
    if (angleDeg >= 66.0f && angleDeg <= 114.0f) {
        outDir = DirectionType::Down;
        return true;
    }
    if (angleDeg <= -66.0f && angleDeg >= -114.0f) {
        outDir = DirectionType::Up;
        return true;
    }
    return false;
}

uint8_t CardinalBit(DirectionType dir) {
    const int idx = static_cast<int>(dir);
    return (idx >= 0 && idx < 4) ? static_cast<uint8_t>(1u << idx) : 0u;
}

} // namespace

void ContinuousArrowController::Reset() {
    hasStart_ = false;
    engaged_ = false;
    lockedSingleDir_ = false;
    startPt_ = {};
    lastPt_ = {};
    anchorPt_ = {};
    pathLen_ = 0.0f;
    startTimeMs_ = 0;
    lastMoveMs_ = 0;
    lastFireMs_ = 0;
    lastDir_ = DirectionType::Right;
}

ContinuousArrowEvent ContinuousArrowController::OnPoint(const Point2D& pt,
                                                        uint64_t nowMs,
                                                        uint8_t allowedDirMask,
                                                        uint8_t singleDirOnlyMask) {
    ContinuousArrowEvent ev;
    if (!hasStart_) {
        hasStart_ = true;
        startPt_ = pt;
        lastPt_ = pt;
        anchorPt_ = pt;
        pathLen_ = 0.0f;
        startTimeMs_ = nowMs;
        lastMoveMs_ = nowMs;
        lastFireMs_ = nowMs;
        return ev;
    }

    if (!engaged_) {
        const float step = Distance(lastPt_, pt);
        if (step >= 0.004f) {
            pathLen_ += step;
            lastPt_ = pt;
            lastMoveMs_ = nowMs;
        }
        const float dx = pt.x - startPt_.x;
        const float dy = pt.y - startPt_.y;
        const float netDist = std::sqrt(dx * dx + dy * dy);
        if (netDist >= kArrowEngageStraightDist &&
            nowMs >= startTimeMs_ &&
            (nowMs - startTimeMs_) >= kArrowEngageMinElapsedMs &&
            pathLen_ > 1e-6f) {
            const float straightness = netDist / pathLen_;
            DirectionType dir = DirectionType::Right;
            if (straightness >= kArrowMinDragStraightness &&
                TryClassifyCardinal(dx, dy, dir) &&
                (allowedDirMask & CardinalBit(dir)) != 0) {
                engaged_ = true;
                lockedSingleDir_ = (singleDirOnlyMask & CardinalBit(dir)) != 0;
                lastDir_ = dir;
                anchorPt_ = pt;
                lastPt_ = pt;
                lastMoveMs_ = nowMs;
                lastFireMs_ = nowMs;
                ev.engaged = true;
                ev.fireNow = true;
                ev.direction = dir;
                return ev;
            }
        }
        return ev;
    }

    // Already engaged.
    ev.engaged = true;
    const float dx = pt.x - anchorPt_.x;
    const float dy = pt.y - anchorPt_.y;

    if (lockedSingleDir_) {
        // Single-direction repeat mode (e.g. Backspace / Delete):
        // only fire when continuing forward along lastDir_; never flip to opposite or perpendicular axis.
        float forwardProgress = 0.0f;
        switch (lastDir_) {
        case DirectionType::Left: forwardProgress = -dx; break;
        case DirectionType::Right: forwardProgress = dx; break;
        case DirectionType::Up: forwardProgress = -dy; break;
        case DirectionType::Down: forwardProgress = dy; break;
        default: break;
        }
        if (forwardProgress < kArrowStepDist) {
            return ev;
        }
        switch (lastDir_) {
        case DirectionType::Left: anchorPt_.x -= kArrowStepDist; anchorPt_.y = pt.y; break;
        case DirectionType::Right: anchorPt_.x += kArrowStepDist; anchorPt_.y = pt.y; break;
        case DirectionType::Up: anchorPt_.y -= kArrowStepDist; anchorPt_.x = pt.x; break;
        case DirectionType::Down: anchorPt_.y += kArrowStepDist; anchorPt_.x = pt.x; break;
        default: break;
        }
        lastPt_ = pt;
        lastMoveMs_ = nowMs;
        lastFireMs_ = nowMs;
        ev.fireNow = true;
        ev.direction = lastDir_;
        return ev;
    }

    // 4-way scrubbing mode: emit a step whenever finger crosses kArrowStepDist along an allowed axis.
    const bool allowHorz = (allowedDirMask & (CardinalBit(DirectionType::Left) | CardinalBit(DirectionType::Right))) != 0;
    const bool allowVert = (allowedDirMask & (CardinalBit(DirectionType::Up) | CardinalBit(DirectionType::Down))) != 0;
    const float effAdx = allowHorz ? std::fabs(dx) : -1.0f;
    const float effAdy = allowVert ? std::fabs(dy) : -1.0f;
    if (std::max(effAdx, effAdy) < kArrowStepDist) {
        return ev;
    }

    DirectionType dir = lastDir_;
    if (effAdx >= effAdy) {
        dir = (dx < 0.0f) ? DirectionType::Left : DirectionType::Right;
        anchorPt_.x += (dx < 0.0f) ? -kArrowStepDist : kArrowStepDist;
        anchorPt_.y = pt.y;
    } else {
        dir = (dy < 0.0f) ? DirectionType::Up : DirectionType::Down;
        anchorPt_.y += (dy < 0.0f) ? -kArrowStepDist : kArrowStepDist;
        anchorPt_.x = pt.x;
    }
    if ((allowedDirMask & CardinalBit(dir)) == 0) {
        return ev;
    }
    lastPt_ = pt;
    lastDir_ = dir;
    lastMoveMs_ = nowMs;
    lastFireMs_ = nowMs;
    ev.fireNow = true;
    ev.direction = dir;
    return ev;
}

ContinuousArrowEvent ContinuousArrowController::OnTick(uint64_t nowMs,
                                                       uint8_t allowedDirMask,
                                                       uint8_t singleDirOnlyMask) {
    ContinuousArrowEvent ev;
    if (!hasStart_) {
        return ev;
    }

    if (!engaged_) {
        if (nowMs >= lastMoveMs_ && (nowMs - lastMoveMs_) >= kArrowEngageHoldMs && pathLen_ > 1e-6f) {
            const float dx = lastPt_.x - startPt_.x;
            const float dy = lastPt_.y - startPt_.y;
            const float netDist = std::sqrt(dx * dx + dy * dy);
            const float straightness = netDist / pathLen_;
            DirectionType dir = DirectionType::Right;
            if (netDist >= kArrowEngageHoldDist &&
                straightness >= kArrowMinEngageStraightness &&
                TryClassifyCardinal(dx, dy, dir) &&
                (allowedDirMask & CardinalBit(dir)) != 0) {
                engaged_ = true;
                lockedSingleDir_ = (singleDirOnlyMask & CardinalBit(dir)) != 0;
                lastDir_ = dir;
                anchorPt_ = lastPt_;
                lastFireMs_ = nowMs;
                ev.engaged = true;
                ev.fireNow = true;
                ev.direction = dir;
            }
        }
        return ev;
    }

    ev.engaged = true;
    if (nowMs >= lastMoveMs_ && (nowMs - lastMoveMs_) >= kArrowHoldRepeatDelayMs &&
        nowMs >= lastFireMs_ && (nowMs - lastFireMs_) >= kArrowHoldRepeatIntervalMs) {
        lastFireMs_ = nowMs;
        ev.fireNow = true;
        ev.direction = lastDir_;
    }
    return ev;
}

bool IsArrowDirectionRule(const GestureRule& rule) {
    if (!rule.enabled || rule.kind != GestureKind::Direction || rule.actionType != ActionType::Hotkey) {
        return false;
    }
    const int d = static_cast<int>(rule.direction);
    if (d < 0 || d >= 4) {
        return false;
    }
    const uint16_t vk = rule.hotkey.vk;
    return (vk == 0x25 || vk == 0x26 || vk == 0x27 || vk == 0x28); // VK_LEFT/UP/RIGHT/DOWN
}

bool IsSingleAxisRepeatDirectionRule(const GestureRule& rule) {
    if (!rule.enabled || rule.kind != GestureKind::Direction || rule.actionType != ActionType::Hotkey) {
        return false;
    }
    const int d = static_cast<int>(rule.direction);
    if (d < 0 || d >= 4) {
        return false;
    }
    const uint16_t vk = rule.hotkey.vk;
    return (vk == 0x08 || vk == 0x2E); // VK_BACK / VK_DELETE
}

bool IsMouseScrollDirectionRule(const GestureRule& rule) {
    if (!rule.enabled || rule.kind != GestureKind::Direction) {
        return false;
    }
    const int d = static_cast<int>(rule.direction);
    if (d < 0 || d >= 4) {
        return false;
    }
    return rule.actionType == ActionType::MouseScrollDown ||
           rule.actionType == ActionType::MouseScrollUp ||
           rule.actionType == ActionType::MouseScrollRight ||
           rule.actionType == ActionType::MouseScrollLeft;
}

bool IsContinuousDirectionRule(const GestureRule& rule) {
    return IsArrowDirectionRule(rule) ||
           IsSingleAxisRepeatDirectionRule(rule) ||
           IsMouseScrollDirectionRule(rule);
}

ContinuousDirectionMasks CollectContinuousDirectionMasks(const std::vector<GestureRule>& rules,
                                                         TriggerChannel channel,
                                                         int fingerCount,
                                                         const std::wstring& foregroundExeLower) {
    ContinuousDirectionMasks masks;
    for (int d = 0; d < 4; ++d) {
        const auto dir = static_cast<DirectionType>(d);
        const int idx = FindMatchingArrowDirectionRule(rules, channel, fingerCount, dir, foregroundExeLower);
        if (idx >= 0 && static_cast<size_t>(idx) < rules.size()) {
            const uint8_t bit = static_cast<uint8_t>(1u << d);
            masks.allowedMask |= bit;
            if (IsSingleAxisRepeatDirectionRule(rules[static_cast<size_t>(idx)])) {
                masks.singleDirOnlyMask |= bit;
            }
        }
    }
    return masks;
}

int FindMatchingArrowDirectionRule(const std::vector<GestureRule>& rules,
                                   TriggerChannel channel,
                                   int fingerCount,
                                   DirectionType dir,
                                   const std::wstring& foregroundExeLower) {
    const std::wstring fgLower = ToLowerAscii(foregroundExeLower);
    auto findInTier = [&](bool appSpecificTier) -> int {
        for (size_t i = 0; i < rules.size(); ++i) {
            const auto& r = rules[i];
            if (!IsContinuousDirectionRule(r) || r.triggerChannel != channel ||
                r.fingerCount != fingerCount || r.direction != dir) {
                continue;
            }
            const bool isAppRule = !r.targetProcess.empty();
            if (isAppRule != appSpecificTier) {
                continue;
            }
            if (isAppRule && ToLowerAscii(r.targetProcess) != fgLower) {
                continue;
            }
            return static_cast<int>(i);
        }
        return -1;
    };

    const int appIdx = findInTier(true);
    return (appIdx >= 0) ? appIdx : findInTier(false);
}

bool HasAnyArrowDirectionRule(const std::vector<GestureRule>& rules,
                              TriggerChannel channel,
                              int fingerCount,
                              const std::wstring& foregroundExeLower) {
    return CollectContinuousDirectionMasks(rules, channel, fingerCount, foregroundExeLower).allowedMask != 0;
}

bool HasMatchingTapRuleKind(const std::vector<GestureRule>& rules,
                            TriggerChannel channel,
                            int fingerCount,
                            GestureKind tapKind,
                            const std::wstring& foregroundExeLower) {
    const std::wstring fgLower = ToLowerAscii(foregroundExeLower);
    for (const auto& r : rules) {
        if (!r.enabled || r.triggerChannel != channel ||
            r.fingerCount != fingerCount || r.kind != tapKind) {
            continue;
        }
        if (!r.targetProcess.empty() && ToLowerAscii(r.targetProcess) != fgLower) {
            continue;
        }
        return true;
    }
    return false;
}

void TapDisambiguator::Reset() {
    hasPending_ = false;
    pendingTimeMs_ = 0;
    pendingExpireMs_ = 0;
    pending_ = {};
}

std::vector<CompletedStroke> TapDisambiguator::SubmitTap(const CompletedStroke& tapStroke,
                                                         uint64_t nowMs,
                                                         bool waitForDoubleTap) {
    std::vector<CompletedStroke> out;
    if (!tapStroke.isTap) {
        return out;
    }

    if (hasPending_) {
        const bool sameCtx = (pending_.triggerChannel == tapStroke.triggerChannel &&
                              pending_.fingerCount == tapStroke.fingerCount);
        const bool withinTime = (nowMs >= pendingTimeMs_ && (nowMs - pendingTimeMs_) <= kDoubleTapWindowMs);
        bool withinDist = true;
        if (!pending_.points.empty() && !tapStroke.points.empty()) {
            withinDist = Distance(pending_.points.front(), tapStroke.points.front()) <= kDoubleTapMaxDist;
        }

        if (sameCtx && withinTime && withinDist && waitForDoubleTap) {
            CompletedStroke dbl = tapStroke;
            dbl.isTap = true;
            dbl.tapCount = 2;
            Reset();
            out.push_back(std::move(dbl));
            return out;
        }

        // Flush previous unrelated/expired pending single tap first.
        out.push_back(std::move(pending_));
        Reset();
    }

    if (!waitForDoubleTap) {
        CompletedStroke single = tapStroke;
        single.isTap = true;
        single.tapCount = 1;
        out.push_back(std::move(single));
        return out;
    }

    pending_ = tapStroke;
    pending_.isTap = true;
    pending_.tapCount = 1;
    pendingTimeMs_ = nowMs;
    pendingExpireMs_ = nowMs + kDoubleTapWindowMs;
    hasPending_ = true;
    return out;
}

bool TapDisambiguator::PollTimeout(uint64_t nowMs, CompletedStroke& outResolved) {
    if (!hasPending_ || nowMs < pendingExpireMs_) {
        return false;
    }
    outResolved = std::move(pending_);
    Reset();
    return true;
}

bool TapDisambiguator::FlushPending(CompletedStroke& outResolved) {
    if (!hasPending_) {
        return false;
    }
    outResolved = std::move(pending_);
    Reset();
    return true;
}

bool UpdateJoystickHintState(bool currentlyVisible,
                             float dxPx,
                             float showThreshPx,
                             float hideThreshPx) {
    const float absDx = std::fabs(dxPx);
    if (absDx >= showThreshPx) {
        return true;
    }
    if (absDx <= hideThreshPx) {
        return false;
    }
    return currentlyVisible;
}

} // namespace touchkey
