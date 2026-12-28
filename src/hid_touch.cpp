#include "hid_touch.h"
#include "ui_draw.h"

#include <hidsdi.h>
#include <hidpi.h>

#include <algorithm>
#include <sstream>

namespace touchkey {

namespace {

constexpr uint16_t kUsagePageGenericDesktop = 0x01;
constexpr uint16_t kUsageX = 0x30;
constexpr uint16_t kUsageY = 0x31;

constexpr uint16_t kUsagePageDigitizer = 0x0D;
constexpr uint16_t kUsageTouchScreen = 0x04;
constexpr uint16_t kUsageTipSwitch = 0x42;
constexpr uint16_t kUsageContactId = 0x51;
constexpr uint16_t kUsageContactCount = 0x54;

constexpr uint64_t kHybridStaleResetMs = 80;

} // namespace

void HidFrameAssembler::Reset() {
    expectingMore_ = false;
    expectedCount_ = 0;
    receivedSlotCount_ = 0;
    lastEmitMs_ = 0;
    pendingContacts_.clear();
}

bool HidFrameAssembler::ProcessReport(uint32_t reportedContactCount,
                                      const std::vector<RawContactSlot>& slots,
                                      uint64_t timestampMs,
                                      float aspectRatio,
                                      TouchFrame& outFrame) {
    if (aspectRatio <= 0.1f) {
        aspectRatio = 1.0f;
    }

    if (reportedContactCount > 0) {
        // First packet of a new logical HID frame; always start fresh so partial frames never mix.
        pendingContacts_.clear();
        expectedCount_ = reportedContactCount;
        receivedSlotCount_ = 0;
        expectingMore_ = true;
    } else if (expectingMore_ && timestampMs >= lastEmitMs_ &&
               (timestampMs - lastEmitMs_) > kHybridStaleResetMs) {
        // Stale continuation timeout: reset and treat this packet as self-contained.
        pendingContacts_.clear();
        expectingMore_ = false;
        expectedCount_ = 0;
        receivedSlotCount_ = 0;
    }

    if (!expectingMore_) {
        // No pending hybrid frame and no contact count header:
        // treat as a self-contained report (some drivers omit ContactCount).
        pendingContacts_.clear();
        for (const auto& s : slots) {
            if (s.tipDown) {
                TouchContact c;
                c.id = s.id;
                c.x = std::clamp(s.normX, 0.0f, 1.0f) * aspectRatio;
                c.y = std::clamp(s.normY, 0.0f, 1.0f);
                pendingContacts_.push_back(c);
            }
        }
        outFrame.timestampMs = timestampMs;
        outFrame.aspectRatio = aspectRatio;
        outFrame.contacts = std::move(pendingContacts_);
        pendingContacts_.clear();
        lastEmitMs_ = timestampMs;
        return true;
    }

    // Add contacts from this packet (deduplicating by ContactId).
    uint32_t meaningfulInPacket = 0;
    for (const auto& s : slots) {
        const bool isMeaningful = s.tipDown || s.id != 0 || s.normX != 0.0f || s.normY != 0.0f;
        if (isMeaningful) {
            ++meaningfulInPacket;
        }
        if (s.tipDown) {
            TouchContact c;
            c.id = s.id;
            c.x = std::clamp(s.normX, 0.0f, 1.0f) * aspectRatio;
            c.y = std::clamp(s.normY, 0.0f, 1.0f);

            auto it = std::find_if(pendingContacts_.begin(), pendingContacts_.end(),
                                   [&](const TouchContact& existing) { return existing.id == c.id; });
            if (it != pendingContacts_.end()) {
                *it = c;
            } else {
                pendingContacts_.push_back(c);
            }
        }
    }
    receivedSlotCount_ += meaningfulInPacket;

    // Emit when we collected all expected active contacts, accounted for all meaningful slots in hybrid streams,
    // or received a full all-empty parallel packet.
    const bool reachedExpected = (pendingContacts_.size() >= expectedCount_);
    const bool reachedSlotTotal = (receivedSlotCount_ >= expectedCount_);
    const bool allEmptyParallel = (reportedContactCount > 0 && meaningfulInPacket == 0 && slots.size() >= expectedCount_);

    if (reachedExpected || reachedSlotTotal || allEmptyParallel) {
        outFrame.timestampMs = timestampMs;
        outFrame.aspectRatio = aspectRatio;
        outFrame.contacts = std::move(pendingContacts_);
        pendingContacts_.clear();
        expectingMore_ = false;
        expectedCount_ = 0;
        receivedSlotCount_ = 0;
        lastEmitMs_ = timestampMs;
        return true;
    }

    lastEmitMs_ = timestampMs;
    return false;
}

bool HidTouchParser::Register(HWND messageHwnd) {
    RAWINPUTDEVICE rid = {};
    rid.usUsagePage = kUsagePageDigitizer;
    rid.usUsage = kUsageTouchScreen;
    rid.dwFlags = RIDEV_INPUTSINK | RIDEV_DEVNOTIFY;
    rid.hwndTarget = messageHwnd;

    if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
        lastError_ = L"RegisterRawInputDevices 失败，错误码: " + std::to_wstring(GetLastError());
        return false;
    }
    lastError_.clear();
    return true;
}

void HidTouchParser::HandleDeviceChange(WPARAM wParam, LPARAM lParam) {
    if (wParam == GIDC_REMOVAL) {
        HANDLE hDev = reinterpret_cast<HANDLE>(lParam);
        auto it = layouts_.find(hDev);
        if (it != layouts_.end()) {
            layouts_.erase(it);
        }
    }
}

void HidTouchParser::ResetAssemblers() {
    for (auto& kv : layouts_) {
        kv.second.assembler.Reset();
    }
}

float HidTouchParser::CurrentScreenAspectRatio() {
    const RECT mon = GetTouchMonitorRect();
    const int w = mon.right - mon.left;
    const int h = mon.bottom - mon.top;
    if (w > 0 && h > 0) {
        return static_cast<float>(w) / static_cast<float>(h);
    }
    return 16.0f / 9.0f;
}

float HidTouchParser::NormalizeAxisValueForTest(ULONG rawValue, int32_t logicalMin, int32_t logicalMax,
                                                uint16_t bitSize, bool isSigned) {
    AxisRange axis;
    axis.valid = true;
    axis.logicalMin = logicalMin;
    axis.logicalMax = logicalMax;
    axis.bitSize = bitSize;
    axis.isSigned = isSigned;
    return NormalizeAxisValue(rawValue, axis);
}

float HidTouchParser::NormalizeAxisValue(ULONG rawValue, const AxisRange& axis) {
    if (!axis.valid) {
        return 0.0f;
    }
    double minV = static_cast<double>(axis.logicalMin);
    double maxV = static_cast<double>(axis.logicalMax);
    double val = 0.0;

    if (axis.isSigned && axis.bitSize > 0 && axis.bitSize <= 32) {
        if (axis.bitSize == 32) {
            val = static_cast<double>(static_cast<int32_t>(rawValue));
        } else {
            const ULONG signBit = 1UL << (axis.bitSize - 1);
            const ULONG mask = (1UL << axis.bitSize) - 1UL;
            const ULONG masked = rawValue & mask;
            const int32_t signedVal = (masked & signBit)
                ? static_cast<int32_t>(masked | (~mask))
                : static_cast<int32_t>(masked);
            val = static_cast<double>(signedVal);
        }
    } else {
        val = static_cast<double>(rawValue);
    }

    if (maxV <= minV) {
        minV = 0.0;
        if (axis.bitSize > 0 && axis.bitSize < 32) {
            maxV = static_cast<double>((1ULL << axis.bitSize) - 1ULL);
        } else {
            maxV = 32767.0;
        }
    }

    if (maxV <= minV) {
        return 0.0f;
    }
    return static_cast<float>(std::clamp((val - minV) / (maxV - minV), 0.0, 1.0));
}

HidTouchParser::DeviceTouchLayout* HidTouchParser::GetOrBuildLayout(HANDLE deviceHandle) {
    auto it = layouts_.find(deviceHandle);
    if (it != layouts_.end()) {
        return it->second.valid ? &it->second : nullptr;
    }

    DeviceTouchLayout layout;
    UINT ppSize = 0;
    if (GetRawInputDeviceInfoW(deviceHandle, RIDI_PREPARSEDDATA, nullptr, &ppSize) != 0 || ppSize == 0) {
        layouts_.emplace(deviceHandle, std::move(layout));
        return nullptr;
    }

    layout.preparsedData.resize(ppSize);
    if (GetRawInputDeviceInfoW(deviceHandle, RIDI_PREPARSEDDATA, layout.preparsedData.data(), &ppSize) == static_cast<UINT>(-1)) {
        layouts_.emplace(deviceHandle, std::move(layout));
        return nullptr;
    }

    UINT nameLen = 0;
    if (GetRawInputDeviceInfoW(deviceHandle, RIDI_DEVICENAME, nullptr, &nameLen) == 0 && nameLen > 0) {
        std::wstring devName(nameLen, L'\0');
        if (GetRawInputDeviceInfoW(deviceHandle, RIDI_DEVICENAME, devName.data(), &nameLen) != static_cast<UINT>(-1)) {
            if (!devName.empty() && devName.back() == L'\0') {
                devName.pop_back();
            }
            layout.deviceName = devName;
        }
    }

    auto* preparsed = reinterpret_cast<PHIDP_PREPARSED_DATA>(layout.preparsedData.data());
    HIDP_CAPS caps = {};
    if (HidP_GetCaps(preparsed, &caps) != HIDP_STATUS_SUCCESS) {
        layouts_.emplace(deviceHandle, std::move(layout));
        return nullptr;
    }

    if (caps.UsagePage != kUsagePageDigitizer || caps.Usage != kUsageTouchScreen) {
        layouts_.emplace(deviceHandle, std::move(layout));
        return nullptr;
    }

    std::unordered_map<uint16_t, ContactSlotLayout> slotMap;

    // Discover TipSwitch buttons per LinkCollection.
    if (caps.NumberInputButtonCaps > 0) {
        USHORT btnCount = caps.NumberInputButtonCaps;
        std::vector<HIDP_BUTTON_CAPS> btnCaps(btnCount);
        if (HidP_GetButtonCaps(HidP_Input, btnCaps.data(), &btnCount, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < btnCount; ++i) {
                const auto& bc = btnCaps[i];
                if (bc.UsagePage != kUsagePageDigitizer) {
                    continue;
                }
                const uint16_t uMin = bc.IsRange ? bc.Range.UsageMin : bc.NotRange.Usage;
                const uint16_t uMax = bc.IsRange ? bc.Range.UsageMax : bc.NotRange.Usage;
                if (kUsageTipSwitch >= uMin && kUsageTipSwitch <= uMax) {
                    auto& slot = slotMap[bc.LinkCollection];
                    slot.linkCollection = bc.LinkCollection;
                    slot.hasTipSwitch = true;
                }
            }
        }
    }

    // Discover ContactCount, ContactId, X, Y value caps.
    if (caps.NumberInputValueCaps > 0) {
        USHORT valCount = caps.NumberInputValueCaps;
        std::vector<HIDP_VALUE_CAPS> valCaps(valCount);
        if (HidP_GetValueCaps(HidP_Input, valCaps.data(), &valCount, preparsed) == HIDP_STATUS_SUCCESS) {
            for (USHORT i = 0; i < valCount; ++i) {
                const auto& vc = valCaps[i];
                const uint16_t usage = vc.IsRange ? vc.Range.UsageMin : vc.NotRange.Usage;

                auto fillAxis = [&](AxisRange& dst, uint16_t u) {
                    dst.valid = true;
                    dst.linkCollection = vc.LinkCollection;
                    dst.usagePage = vc.UsagePage;
                    dst.usage = u;
                    dst.logicalMin = vc.LogicalMin;
                    dst.logicalMax = vc.LogicalMax;
                    dst.bitSize = vc.BitSize;
                    dst.isSigned = (vc.LogicalMin < 0);
                };

                if (vc.UsagePage == kUsagePageDigitizer && usage == kUsageContactCount) {
                    layout.hasContactCount = true;
                    layout.contactCountLink = vc.LinkCollection;
                } else if (vc.UsagePage == kUsagePageDigitizer && usage == kUsageContactId) {
                    auto& slot = slotMap[vc.LinkCollection];
                    slot.linkCollection = vc.LinkCollection;
                    fillAxis(slot.contactId, kUsageContactId);
                } else if (vc.UsagePage == kUsagePageGenericDesktop && usage == kUsageX) {
                    auto& slot = slotMap[vc.LinkCollection];
                    slot.linkCollection = vc.LinkCollection;
                    fillAxis(slot.x, kUsageX);
                } else if (vc.UsagePage == kUsagePageGenericDesktop && usage == kUsageY) {
                    auto& slot = slotMap[vc.LinkCollection];
                    slot.linkCollection = vc.LinkCollection;
                    fillAxis(slot.y, kUsageY);
                }
            }
        }
    }

    for (auto& kv : slotMap) {
        if (kv.second.hasTipSwitch && kv.second.x.valid && kv.second.y.valid) {
            layout.slots.push_back(kv.second);
        }
    }

    std::sort(layout.slots.begin(), layout.slots.end(),
              [](const ContactSlotLayout& a, const ContactSlotLayout& b) {
                  return a.linkCollection < b.linkCollection;
              });

    if (!layout.slots.empty()) {
        layout.valid = true;
        const ULONG maxUsages = HidP_MaxUsageListLength(HidP_Input, kUsagePageDigitizer, preparsed);
        layout.maxUsageLen = std::max<ULONG>(16, maxUsages);
        detectedTouchDevice_ = true;
        std::wostringstream oss;
        oss << L"已识别触屏 (" << layout.slots.size() << L" 个槽位"
            << (layout.hasContactCount ? L", 含 ContactCount)" : L")");
        lastDeviceSummary_ = oss.str();
    }

    auto inserted = layouts_.emplace(deviceHandle, std::move(layout));
    return inserted.first->second.valid ? &inserted.first->second : nullptr;
}

bool HidTouchParser::HandleRawInput(LPARAM lParam, uint64_t timestampMs, std::vector<TouchFrame>& outFrames) {
    outFrames.clear();
    UINT dataSize = 0;
    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &dataSize, sizeof(RAWINPUTHEADER)) != 0 ||
        dataSize == 0) {
        return false;
    }

    if (rawInputBuffer_.size() < dataSize) {
        rawInputBuffer_.resize(dataSize);
    }

    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, rawInputBuffer_.data(), &dataSize, sizeof(RAWINPUTHEADER)) !=
        dataSize) {
        return false;
    }

    const auto* raw = reinterpret_cast<const RAWINPUT*>(rawInputBuffer_.data());
    if (raw->header.dwType != RIM_TYPEHID) {
        return false;
    }

    DeviceTouchLayout* layout = GetOrBuildLayout(raw->header.hDevice);
    if (!layout || !layout->valid) {
        return false;
    }

    auto* preparsed = reinterpret_cast<PHIDP_PREPARSED_DATA>(layout->preparsedData.data());
    const DWORD reportSize = raw->data.hid.dwSizeHid;
    const DWORD reportCount = raw->data.hid.dwCount;
    if (reportSize == 0 || reportCount == 0) {
        return false;
    }

    const float aspect = CurrentScreenAspectRatio();
    const BYTE* reportBase = raw->data.hid.bRawData;
    const size_t headerOffset = offsetof(RAWINPUT, data.hid.bRawData);
    if (headerOffset >= dataSize) {
        return false;
    }
    const size_t maxBytes = dataSize - headerOffset;

    for (DWORD r = 0; r < reportCount; ++r) {
        const size_t offset = static_cast<size_t>(r) * static_cast<size_t>(reportSize);
        if (offset + static_cast<size_t>(reportSize) > maxBytes) {
            break;
        }
        const PCHAR reportPtr = const_cast<PCHAR>(reinterpret_cast<const char*>(reportBase + offset));

        ULONG contactCount = 0;
        if (layout->hasContactCount) {
            if (HidP_GetUsageValue(HidP_Input, kUsagePageDigitizer, layout->contactCountLink,
                                  kUsageContactCount, &contactCount, preparsed, reportPtr, reportSize) !=
                HIDP_STATUS_SUCCESS) {
                contactCount = 0;
            }
        }

        parsedSlots_.clear();
        if (parsedSlots_.capacity() < layout->slots.size()) {
            parsedSlots_.reserve(layout->slots.size());
        }
        if (usageScratch_.size() < layout->maxUsageLen) {
            usageScratch_.resize(layout->maxUsageLen);
        }

        for (size_t si = 0; si < layout->slots.size(); ++si) {
            const auto& slotLayout = layout->slots[si];
            ULONG usageLen = layout->maxUsageLen;
            bool tipDown = false;
            if (HidP_GetUsages(HidP_Input, kUsagePageDigitizer, slotLayout.linkCollection,
                               usageScratch_.data(), &usageLen, preparsed, reportPtr, reportSize) == HIDP_STATUS_SUCCESS) {
                for (ULONG ui = 0; ui < usageLen; ++ui) {
                    if (usageScratch_[ui] == kUsageTipSwitch) {
                        tipDown = true;
                        break;
                    }
                }
            }

            ULONG contactId = static_cast<ULONG>(si);
            if (slotLayout.contactId.valid) {
                ULONG idVal = 0;
                if (HidP_GetUsageValue(HidP_Input, slotLayout.contactId.usagePage, slotLayout.linkCollection,
                                      slotLayout.contactId.usage, &idVal, preparsed, reportPtr, reportSize) ==
                    HIDP_STATUS_SUCCESS) {
                    contactId = idVal;
                }
            }

            ULONG rawX = 0;
            ULONG rawY = 0;
            if (HidP_GetUsageValue(HidP_Input, slotLayout.x.usagePage, slotLayout.linkCollection,
                                  slotLayout.x.usage, &rawX, preparsed, reportPtr, reportSize) !=
                HIDP_STATUS_SUCCESS) {
                continue;
            }
            if (HidP_GetUsageValue(HidP_Input, slotLayout.y.usagePage, slotLayout.linkCollection,
                                  slotLayout.y.usage, &rawY, preparsed, reportPtr, reportSize) !=
                HIDP_STATUS_SUCCESS) {
                continue;
            }

            RawContactSlot slot;
            slot.id = contactId;
            slot.tipDown = tipDown;
            slot.normX = NormalizeAxisValue(rawX, slotLayout.x);
            slot.normY = NormalizeAxisValue(rawY, slotLayout.y);
            parsedSlots_.push_back(slot);
        }

        TouchFrame frame;
        if (layout->assembler.ProcessReport(contactCount, parsedSlots_, timestampMs, aspect, frame)) {
            outFrames.push_back(std::move(frame));
        }
    }

    return !outFrames.empty();
}

} // namespace touchkey
