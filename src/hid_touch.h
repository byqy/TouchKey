#pragma once

#include "gesture_recognizer.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace touchkey {

struct RawContactSlot {
    uint32_t id = 0;
    bool tipDown = false;
    float normX = 0.0f; // [0, 1]
    float normY = 0.0f; // [0, 1]
};

// Combines parallel and hybrid/serial multi-touch HID reports into complete frames.
// Pure C++ so it can be unit-tested without physical touch hardware.
class HidFrameAssembler {
public:
    // reportedContactCount: 0 means "continuation packet" in hybrid/serial streams.
    // aspectRatio: screenW / screenH (used to correct X so circles/S/L are isotropic).
    // Returns true when outFrame contains a completed snapshot (including empty frame on all-up).
    bool ProcessReport(uint32_t reportedContactCount,
                       const std::vector<RawContactSlot>& slots,
                       uint64_t timestampMs,
                       float aspectRatio,
                       TouchFrame& outFrame);

    void Reset();

private:
    bool expectingMore_ = false;
    uint32_t expectedCount_ = 0;
    uint32_t receivedSlotCount_ = 0;
    uint64_t lastEmitMs_ = 0;
    std::vector<TouchContact> pendingContacts_;
};

class HidTouchParser {
public:
    HidTouchParser() = default;
    ~HidTouchParser() = default;

    bool Register(HWND messageHwnd);
    void HandleDeviceChange(WPARAM wParam, LPARAM lParam);
    bool HandleRawInput(LPARAM lParam, uint64_t timestampMs, std::vector<TouchFrame>& outFrames);

    bool HasDetectedTouchDevice() const { return detectedTouchDevice_; }
    std::wstring LastDeviceSummary() const { return lastDeviceSummary_; }
    std::wstring LastError() const { return lastError_; }

    void ResetAssemblers();
    static float NormalizeAxisValueForTest(ULONG rawValue, int32_t logicalMin, int32_t logicalMax, uint16_t bitSize, bool isSigned);

private:
    struct AxisRange {
        bool valid = false;
        uint16_t linkCollection = 0;
        uint16_t usagePage = 0;
        uint16_t usage = 0;
        int32_t logicalMin = 0;
        int32_t logicalMax = 0;
        uint16_t bitSize = 0;
        bool isSigned = false;
    };

    struct ContactSlotLayout {
        uint16_t linkCollection = 0;
        bool hasTipSwitch = false;
        AxisRange contactId;
        AxisRange x;
        AxisRange y;
    };

    struct DeviceTouchLayout {
        bool valid = false;
        std::vector<uint8_t> preparsedData;
        uint16_t contactCountLink = 0;
        bool hasContactCount = false;
        ULONG maxUsageLen = 16;
        std::vector<ContactSlotLayout> slots;
        std::wstring deviceName;
        HidFrameAssembler assembler;
    };

    DeviceTouchLayout* GetOrBuildLayout(HANDLE deviceHandle);
    static float NormalizeAxisValue(ULONG rawValue, const AxisRange& axis);
    static float CurrentScreenAspectRatio();

    std::unordered_map<HANDLE, DeviceTouchLayout> layouts_;
    std::vector<uint8_t> rawInputBuffer_;
    std::vector<uint16_t> usageScratch_;
    std::vector<RawContactSlot> parsedSlots_;
    bool detectedTouchDevice_ = false;
    std::wstring lastDeviceSummary_ = L"等待触控上报...";
    std::wstring lastError_;
};

} // namespace touchkey
