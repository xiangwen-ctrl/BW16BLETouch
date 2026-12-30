#include "BW16BLETouch.h"
#include <atomic>
#include <BLEDevice.h>
#include <BLEHIDDevice.h>
#include <gap_bond_le.h>
#include <gap_conn_le.h>
#include <gap_storage_le.h>
#include <profile_client.h>
#include <string.h>

namespace {
const uint8_t touchReportId = 1;
uint8_t touchMap[] = {
    0x05, 0x0D,        // Digitizers
    0x09, 0x04,        // Touch Screen
    0xA1, 0x01,        // Application collection
    0x85, touchReportId,
    0x09, 0x22,        // Finger
    0xA1, 0x02,        // Logical collection
    0x09, 0x42,        // Tip Switch
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x01, 0x95, 0x01, 0x81, 0x02,
    0x75, 0x07, 0x95, 0x01, 0x81, 0x03,  // Padding
    0x09, 0x51,        // Contact Identifier
    0x25, 0x7F, 0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
    0x05, 0x01,        // Generic Desktop
    0x09, 0x30, 0x09, 0x31,               // X, Y
    0x15, 0x00, 0x26, 0xFF, 0x7F,         // Logical range 0..32767
    0x75, 0x10, 0x95, 0x02, 0x81, 0x02,   // Two absolute 16-bit values
    0xC0,              // End Finger
    0x05, 0x0D, 0x09, 0x54,               // Contact Count
    0x15, 0x00, 0x25, 0x01,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x02,
    0x91, 0x03,        // One reserved output byte for the SDK's output report
    0xC0               // End Touch Screen
};

struct Point {
    uint16_t x, y;
};

struct MappedWaypoint {
    uint16_t x;
    uint16_t y;
    uint16_t travelMs;
    uint16_t holdMs;
};

enum class GesturePhase : uint8_t {
    Idle,
    Holding,
    Moving,
    DoubleTapHold1,
    DoubleTapGap,
    DoubleTapHold2
};

struct GestureState {
    GesturePhase phase;
    uint32_t epoch;
    unsigned long stageStartMs;
    MappedWaypoint waypoints[BW16BLETouch::maxAsyncPathPoints];
    const BW16BLETouch::PathPoint* externalPoints;
    BW16BLETouch::Units externalUnits;
    size_t count;
    size_t segIndex;
    uint16_t stepsPerSegment;
    uint16_t step;
    uint16_t intervalMs;
    BW16BLETouch::Easing easing;
    Point segStart;
    Point segEnd;
    uint16_t segTravelMs;
    uint16_t currentHoldMs;
    bool completed;
};

const uint16_t hidMax = 32767;
const float autoLowLatencyMaxMs = 15.0f;
const unsigned long autoConnDelayMs = 600;
const unsigned long autoConnRetryMs = 1000;
const uint8_t autoConnMaxAttempts = 3;
bool hidInitialized = false;
bool running = false;
bool touching = false;
uint8_t batteryLevel = 100;
GestureState gesture = {};
// The stack reuses slot 0, including when the same bonded peer reconnects.
// Callbacks run on the BLE task. Gesture and retry state belong to the sketch task.
std::atomic<uint32_t> linkEpoch{1};
std::atomic<uint32_t> cccdEpoch{0};
std::atomic<bool> cccdSubscribed{false};
uint32_t contactEpoch = 0;
uint32_t readySeenEpoch = 0;
unsigned long readySeenMs = 0;
uint8_t autoConnAttempts = 0;
unsigned long lastAutoConnAttemptMs = 0;
uint32_t userConnOverrideEpoch = 0;
uint32_t bondedCccdEpoch = 0;
bool bondedCccdFound = false;

void onDisconnect(uint8_t connId) {
    if (connId == 0) {
        cccdSubscribed.store(false, std::memory_order_relaxed);
        linkEpoch.fetch_add(1, std::memory_order_release);
    }
}

void onTouchCccdUpdate(BLECharacteristic* chr, uint8_t connId, uint16_t cccBits) {
    if (connId != 0 || !chr) return;
    cccdSubscribed.store((cccBits & GATT_CLIENT_CHAR_CONFIG_NOTIFY) != 0, std::memory_order_relaxed);
    cccdEpoch.store(linkEpoch.load(std::memory_order_acquire), std::memory_order_release);
}

void attachTouchCccdObserver() {
    BLEService& hid = BLEHIDDev.hidService();
    for (uint8_t i = 0; i < MAX_NUM_CHARS; ++i) {
        BLECharacteristic* chr = hid.getCharacteristic(i);
        if (!chr) break;
        if (chr->getUUID() == BLEUUID(REPORT_CHAR_UUID) &&
            chr->getReportRefID() == touchReportId &&
            chr->getReportRefType() == 0x01) {
            chr->setCCCDCallback(onTouchCccdUpdate);
            break;
        }
    }
}

bool registerDisconnectObserver() {
    static T_FUN_CLIENT_CBS callbacks{};
    callbacks.disconnect_cb = onDisconnect;
    T_CLIENT_ID id;
    client_init(1);
    return client_register_spec_client_cb(&id, &callbacks);
}

bool isLinkConnectedRaw() {
    if (contactEpoch != linkEpoch.load(std::memory_order_acquire)) touching = false;
    if (running && BLE.connected(0)) return true;
    touching = false;
    return false;
}

bool isLinkAuthenticatedRaw() {
    T_GAP_SEC_LEVEL secLevel = GAP_SEC_LEVEL_NO;
    return le_bond_get_sec_level(0, &secLevel) == GAP_CAUSE_SUCCESS &&
           secLevel != GAP_SEC_LEVEL_NO;
}

bool isHidSubscribedRaw(uint32_t epoch) {
    if (cccdEpoch.load(std::memory_order_acquire) == epoch) {
        return cccdSubscribed.load(std::memory_order_relaxed);
    }
    if (bondedCccdEpoch == epoch) {
        return bondedCccdFound;
    }
    uint8_t addr[GAP_BD_ADDR_LEN] = {};
    uint8_t addrType = 0;
    if (le_get_conn_addr(0, addr, &addrType)) {
        T_LE_KEY_ENTRY* entry =
            le_find_key_entry(addr, static_cast<T_GAP_REMOTE_ADDR_TYPE>(addrType));
        bondedCccdFound = entry && ((entry->flags & LE_KEY_STORE_CCCD_DATA_BIT) != 0);
        bondedCccdEpoch = epoch;
        return bondedCccdFound;
    }
    return false;
}

void clearGestureState(bool completed) {
    gesture.phase = GesturePhase::Idle;
    gesture.externalPoints = nullptr;
    gesture.count = 0;
    gesture.segIndex = 0;
    gesture.step = 0;
    gesture.completed = completed;
}

bool isGestureActiveRaw() {
    if (gesture.phase == GesturePhase::Idle) return false;
    if (!isLinkConnectedRaw() || gesture.epoch != linkEpoch.load(std::memory_order_acquire)) {
        clearGestureState(false);
        return false;
    }
    return true;
}

void resetLinkTracking() {
    clearGestureState(false);
    cccdSubscribed.store(false, std::memory_order_relaxed);
    cccdEpoch.store(0, std::memory_order_relaxed);
    readySeenEpoch = 0;
    autoConnAttempts = 0;
    userConnOverrideEpoch = 0;
    bondedCccdEpoch = 0;
    bondedCccdFound = false;
    linkEpoch.fetch_add(1, std::memory_order_release);
}

bool sendConnParamUpdate(float minMs, float maxMs, uint16_t latency, uint16_t timeoutMs) {
    if (!isLinkConnectedRaw()) return false;
    if (!(minMs >= 7.5f) || !(maxMs <= 4000.0f) || !(minMs <= maxMs)) return false;
    if (latency > 499 || timeoutMs < 100 || timeoutMs > 32000) return false;

    const uint16_t minUnits = static_cast<uint16_t>(minMs / 1.25f + 0.5f);
    const uint16_t maxUnits = static_cast<uint16_t>(maxMs / 1.25f + 0.5f);
    if (minUnits < 6 || maxUnits > 3200 || minUnits > maxUnits) return false;

    // Bluetooth Core Spec: supervision_timeout > (1 + latency) * max_interval * 2.
    const uint32_t minTimeoutMs =
        (static_cast<uint32_t>(1U + latency) * maxUnits * 5UL + 1UL) / 2UL;
    if (timeoutMs <= minTimeoutMs) return false;

    const uint16_t supvTout = static_cast<uint16_t>(timeoutMs / 10U);
    const uint16_t ceMin = static_cast<uint16_t>(2U * (minUnits - 1U));
    const uint16_t ceMax = static_cast<uint16_t>(2U * (maxUnits - 1U));
    return le_update_conn_param(0, minUnits, maxUnits, latency, supvTout, ceMin, ceMax) ==
           GAP_CAUSE_SUCCESS;
}

void maybeRequestLowLatency(uint32_t epoch) {
    if (userConnOverrideEpoch == epoch) return;
    const unsigned long now = millis();
    if (readySeenEpoch != epoch) {
        readySeenEpoch = epoch;
        readySeenMs = now;
        autoConnAttempts = 0;
        return;
    }
    if (autoConnAttempts >= autoConnMaxAttempts) return;
    if (autoConnAttempts == 0) {
        if (now - readySeenMs < autoConnDelayMs) return;
    } else if (now - lastAutoConnAttemptMs < autoConnRetryMs) {
        return;
    }
    uint16_t units = 0;
    if (le_get_conn_param(GAP_PARAM_CONN_INTERVAL, &units, 0) == GAP_CAUSE_SUCCESS &&
        units > 0 && units * 1.25f <= autoLowLatencyMaxMs) {
        autoConnAttempts = autoConnMaxAttempts;
        return;
    }
    ++autoConnAttempts;
    lastAutoConnAttemptMs = now;
    sendConnParamUpdate(7.5f, 15.0f, 0, 4000);
}
uint16_t width = 0, height = 0, rotation = 0;
Point last = {0, 0};

uint16_t pixelCenter(int32_t coordinate, uint16_t extent) {
    return uint16_t(((2UL * coordinate + 1) * 16384UL) / extent);
}

bool mapPoint(int32_t x, int32_t y, BW16BLETouch::Units units, Point& out) {
    if (x < 0 || y < 0) return false;
    if (units == BW16BLETouch::Units::Pixels) {
        if (x >= width || y >= height) return false;
        x = pixelCenter(x, width);
        y = pixelCenter(y, height);
    } else if (units != BW16BLETouch::Units::Hid || x > hidMax || y > hidMax) {
        return false;
    }
    // Convert the clockwise-rotated screenshot back into the native HID frame.
    uint16_t u = uint16_t(x), v = uint16_t(y);
    switch (rotation) {
        case 90:  out = {v, uint16_t(hidMax - u)}; break;
        case 180: out = {uint16_t(hidMax - u), uint16_t(hidMax - v)}; break;
        case 270: out = {uint16_t(hidMax - v), u}; break;
        default:  out = {u, v};
    }
    return true;
}

bool isValidEasing(BW16BLETouch::Easing easing) {
    return easing == BW16BLETouch::Easing::Linear ||
           easing == BW16BLETouch::Easing::EaseInOut ||
           easing == BW16BLETouch::Easing::EaseIn ||
           easing == BW16BLETouch::Easing::EaseOut;
}

uint16_t interpolateAxis(uint16_t start, uint16_t finish, uint16_t step,
                         uint16_t steps, BW16BLETouch::Easing easing) {
    if (step == 0) return start;
    if (step >= steps) return finish;
    const int32_t delta = int32_t(finish) - int32_t(start);
    if (easing == BW16BLETouch::Easing::Linear) {
        return uint16_t(int32_t(start) + (delta * int32_t(step)) / int32_t(steps));
    }
    const float t = float(step) / float(steps);
    float u = t;
    if (easing == BW16BLETouch::Easing::EaseIn) {
        u = t * t;
    } else if (easing == BW16BLETouch::Easing::EaseOut) {
        u = t * (2.0f - t);
    } else {
        u = t * t * (3.0f - 2.0f * t);
    }
    const float offset = float(delta) * u;
    int32_t value = int32_t(start) + int32_t(offset >= 0.0f ? offset + 0.5f : offset - 0.5f);
    if (value < 0) value = 0;
    else if (value > int32_t(hidMax)) value = int32_t(hidMax);
    return uint16_t(value);
}

bool sendPoint(Point point, bool down, uint32_t epoch) {
    if (!BW16BLETouch::isConnected() || linkEpoch.load() != epoch) return false;
    uint8_t report[] = {uint8_t(down), 0, uint8_t(point.x), uint8_t(point.x >> 8),
                        uint8_t(point.y), uint8_t(point.y >> 8), 1};
    BLEHIDDev.inputReport(touchReportId, report, sizeof(report));
    last = point;
    contactEpoch = epoch;
    touching = down;
    return linkEpoch.load() == epoch;
}

bool fetchWaypoint(size_t index, MappedWaypoint& out) {
    if (index >= gesture.count) return false;
    if (gesture.externalPoints) {
        Point p;
        const BW16BLETouch::PathPoint& raw = gesture.externalPoints[index];
        if (!mapPoint(raw.x, raw.y, gesture.externalUnits, p)) return false;
        out = {p.x, p.y, raw.travelMs, raw.holdMs};
        return true;
    }
    out = gesture.waypoints[index];
    return true;
}

bool beginNextSegmentOrRelease(unsigned long now) {
    if (gesture.segIndex + 1 < gesture.count) {
        MappedWaypoint nextWp;
        if (!fetchWaypoint(gesture.segIndex + 1, nextWp)) {
            clearGestureState(false);
            return false;
        }
        gesture.segStart = gesture.segEnd;
        gesture.segEnd = {nextWp.x, nextWp.y};
        gesture.segTravelMs = nextWp.travelMs;
        gesture.currentHoldMs = nextWp.holdMs;
        gesture.segIndex += 1;
        gesture.step = 1;
        gesture.stageStartMs = now;
        gesture.phase = GesturePhase::Moving;
        return true;
    }
    const bool ok = sendPoint(gesture.segEnd, false, gesture.epoch);
    clearGestureState(ok);
    return false;
}

bool startSingleHoldInternal(Point point, uint16_t holdMs, uint32_t epoch) {
    if (!sendPoint(point, true, epoch)) return false;
    clearGestureState(false);
    gesture.phase = GesturePhase::Holding;
    gesture.epoch = epoch;
    gesture.stageStartMs = millis();
    gesture.waypoints[0] = {point.x, point.y, 0, holdMs};
    gesture.count = 1;
    gesture.segIndex = 0;
    gesture.segStart = point;
    gesture.segEnd = point;
    gesture.currentHoldMs = holdMs;
    return true;
}

bool startDoubleTapInternal(Point point, uint16_t intervalMs, uint32_t epoch) {
    if (!sendPoint(point, true, epoch)) return false;
    clearGestureState(false);
    gesture.phase = GesturePhase::DoubleTapHold1;
    gesture.epoch = epoch;
    gesture.stageStartMs = millis();
    gesture.segStart = point;
    gesture.segEnd = point;
    gesture.intervalMs = intervalMs;
    return true;
}

bool startPathInternal(const BW16BLETouch::PathPoint* points, size_t count,
                       uint16_t stepsPerSegment, BW16BLETouch::Units units,
                       BW16BLETouch::Easing easing, bool allowExternal) {
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    if (!points || count < 2 || !stepsPerSegment || !isValidEasing(easing) ||
        !BW16BLETouch::isConnected() || touching || isGestureActiveRaw() ||
        points[0].travelMs != 0) return false;
    if (!allowExternal && count > BW16BLETouch::maxAsyncPathPoints) return false;

    const bool useExternal = count > BW16BLETouch::maxAsyncPathPoints;
    Point first = {0, 0};
    for (size_t i = 0; i < count; ++i) {
        Point mapped;
        if (!mapPoint(points[i].x, points[i].y, units, mapped) ||
            (i > 0 && points[i].travelMs < stepsPerSegment)) return false;
        if (i == 0) first = mapped;
        if (!useExternal) {
            gesture.waypoints[i] = {mapped.x, mapped.y, points[i].travelMs, points[i].holdMs};
        }
    }

    if (!sendPoint(first, true, epoch)) return false;
    const unsigned long now = millis();
    gesture.phase = GesturePhase::Holding;
    gesture.epoch = epoch;
    gesture.stageStartMs = now;
    gesture.externalPoints = useExternal ? points : nullptr;
    gesture.externalUnits = units;
    gesture.count = count;
    gesture.segIndex = 0;
    gesture.stepsPerSegment = stepsPerSegment;
    gesture.step = 0;
    gesture.easing = easing;
    gesture.segStart = first;
    gesture.segEnd = first;
    gesture.segTravelMs = 0;
    gesture.currentHoldMs = points[0].holdMs;
    gesture.completed = false;

    if (gesture.currentHoldMs == 0) {
        beginNextSegmentOrRelease(now);
    }
    return true;
}

bool stepGesture(unsigned long now) {
    while (isGestureActiveRaw()) {
        const unsigned long elapsed = now - gesture.stageStartMs;
        switch (gesture.phase) {
            case GesturePhase::Holding:
                if (elapsed < gesture.currentHoldMs) return true;
                if (!beginNextSegmentOrRelease(now)) return false;
                break;

            case GesturePhase::Moving: {
                const uint32_t firstDue =
                    (uint32_t(gesture.segTravelMs) * gesture.step) / gesture.stepsPerSegment;
                if (elapsed < firstDue) return true;
                uint16_t targetStep = gesture.step;
                while (targetStep < gesture.stepsPerSegment) {
                    const uint32_t nextDue =
                        (uint32_t(gesture.segTravelMs) * (targetStep + 1)) /
                        gesture.stepsPerSegment;
                    if (elapsed >= nextDue) ++targetStep;
                    else break;
                }
                const Point next = {
                    interpolateAxis(gesture.segStart.x, gesture.segEnd.x, targetStep,
                                    gesture.stepsPerSegment, gesture.easing),
                    interpolateAxis(gesture.segStart.y, gesture.segEnd.y, targetStep,
                                    gesture.stepsPerSegment, gesture.easing)
                };
                if (!sendPoint(next, true, gesture.epoch)) {
                    clearGestureState(false);
                    return false;
                }
                if (targetStep < gesture.stepsPerSegment) {
                    gesture.step = uint16_t(targetStep + 1);
                    return true;
                }
                gesture.stageStartMs = now;
                gesture.phase = GesturePhase::Holding;
                break;
            }

            case GesturePhase::DoubleTapHold1:
                if (elapsed < 60) return true;
                if (!sendPoint(gesture.segStart, false, gesture.epoch)) {
                    clearGestureState(false);
                    return false;
                }
                gesture.stageStartMs = now;
                gesture.phase = GesturePhase::DoubleTapGap;
                break;

            case GesturePhase::DoubleTapGap:
                if (elapsed < gesture.intervalMs) return true;
                if (!sendPoint(gesture.segStart, true, gesture.epoch)) {
                    clearGestureState(false);
                    return false;
                }
                gesture.stageStartMs = now;
                gesture.phase = GesturePhase::DoubleTapHold2;
                break;

            case GesturePhase::DoubleTapHold2: {
                if (elapsed < 60) return true;
                const bool ok = sendPoint(gesture.segStart, false, gesture.epoch);
                clearGestureState(ok);
                return false;
            }

            default:
                clearGestureState(false);
                return false;
        }
    }
    return false;
}

uint32_t nextDueDelayMs(unsigned long now) {
    uint32_t due = 0;
    switch (gesture.phase) {
        case GesturePhase::Holding:
            due = gesture.currentHoldMs;
            break;
        case GesturePhase::Moving:
            due = (uint32_t(gesture.segTravelMs) * gesture.step) / gesture.stepsPerSegment;
            break;
        case GesturePhase::DoubleTapHold1:
        case GesturePhase::DoubleTapHold2:
            due = 60;
            break;
        case GesturePhase::DoubleTapGap:
            due = gesture.intervalMs;
            break;
        default:
            return 0;
    }
    const unsigned long elapsed = now - gesture.stageStartMs;
    return elapsed >= due ? 0 : uint32_t(due - elapsed);
}

bool runBlockingGesture() {
    while (isGestureActiveRaw()) {
        const uint32_t remaining = nextDueDelayMs(millis());
        if (remaining > 0) {
            delay(remaining < 10 ? remaining : 10);
        }
        BW16BLETouch::update();
    }
    return gesture.completed;
}
} // namespace

constexpr size_t BW16BLETouch::maxAsyncPathPoints;

bool BW16BLETouch::begin(const char* name, const char* manufacturer) {
    // 31-byte advertisement minus flags, appearance, HID UUID, and name header.
    // AmebaBLE's Device Information strings have 20-byte buffers.
    if (running || !name || !*name || strlen(name) > 18 ||
        !manufacturer || !*manufacturer || strlen(manufacturer) > 20) return false;
    if (!hidInitialized) {
        // AmebaD 3.1.7 retains these HID service objects across BLE.deinit().
        // Allocate them once, then register them below on every BLE start.
        BLEHIDDev.setNumInputReport(1);
        BLEHIDDev.setNumOutputReport(1); // SDK 3.1.7 allocates even with count zero.
        BLEHIDDev.init();
        BLEHIDDev.setHidInfo(0x0111, 0x00, 0x03); // RemoteWake | NormallyConnectable
        BLEHIDDev.setReportMap(touchMap, sizeof(touchMap));
        attachTouchCccdObserver();
        hidInitialized = true;
    }
    BLEHIDDev.setModelString(name);
    BLEHIDDev.setManufacturerString(manufacturer);
    BLEHIDDev.setBattLevel(batteryLevel);

    BLEAdvertData adv;
    adv.addFlags(GAP_ADTYPE_FLAGS_GENERAL | GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED);
    adv.addCompleteName(name);
    adv.addAppearance(GAP_GATT_APPEARANCE_HUMAN_INTERFACE_DEVICE);
    adv.addCompleteServices(BLEUUID(HID_SERVICE_UUID));

    const uint16_t authFlags = GAP_AUTHEN_BIT_BONDING_FLAG | GAP_AUTHEN_BIT_SC_FLAG;
    BLE.init();
    BLE.configAdvert()->setMinInterval(20);
    BLE.configAdvert()->setMaxInterval(40);
    BLE.configAdvert()->setAdvData(adv);
    BLE.setDeviceName(name);
    BLE.setDeviceAppearance(GAP_GATT_APPEARANCE_HUMAN_INTERFACE_DEVICE);
    BLE.configSecurity()->setPairable(true);
    BLE.configSecurity()->setAuthFlags(authFlags);
    BLE.configSecurity()->setIOCapability(GAP_IO_CAP_NO_INPUT_NO_OUTPUT);
    BLE.configSecurity()->setSecReqEnable(true);
    BLE.configSecurity()->setSecReqFlags(authFlags);
    BLE.configServer(3);
    BLE.addService(BLEHIDDev.hidService());
    BLE.addService(BLEHIDDev.battService());
    BLE.addService(BLEHIDDev.devInfoService());
    BLE.beginPeripheral();
    // Realtek client_init() needs the running stack and its configured link count.
    if (!registerDisconnectObserver()) {
        BLE.deinit();
        return false;
    }
    resetLinkTracking();
    running = true;
    return true;
}

bool BW16BLETouch::isConnected() {
    if (!isLinkConnectedRaw()) return false;
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    const bool needAutoConn =
        userConnOverrideEpoch != epoch &&
        !(readySeenEpoch == epoch && autoConnAttempts >= autoConnMaxAttempts);
    if (needAutoConn && isLinkAuthenticatedRaw() && isHidSubscribedRaw(epoch)) {
        maybeRequestLowLatency(epoch);
    }
    return true;
}

bool BW16BLETouch::isAuthenticated() {
    return isLinkConnectedRaw() && isLinkAuthenticatedRaw();
}

bool BW16BLETouch::isReady() {
    if (!isLinkConnectedRaw()) return false;
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    if (!isLinkAuthenticatedRaw() || !isHidSubscribedRaw(epoch)) return false;
    maybeRequestLowLatency(epoch);
    return true;
}

float BW16BLETouch::connIntervalMs() {
    if (!isLinkConnectedRaw()) return 0.0f;
    uint16_t units = 0;
    if (le_get_conn_param(GAP_PARAM_CONN_INTERVAL, &units, 0) != GAP_CAUSE_SUCCESS || units == 0) {
        return 0.0f;
    }
    return units * 1.25f;
}

bool BW16BLETouch::requestConnInterval(float minMs, float maxMs,
                                       uint16_t latency, uint16_t timeoutMs) {
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    if (!sendConnParamUpdate(minMs, maxMs, latency, timeoutMs)) return false;
    userConnOverrideEpoch = epoch;
    return true;
}

bool BW16BLETouch::setBatteryLevel(uint8_t level) {
    if (level > 100) return false;
    batteryLevel = level;
    if (hidInitialized) {
        BLEHIDDev.setBattLevel(level);
    }
    return true;
}

uint8_t BW16BLETouch::bondCount() {
    if (!running) return 0;
    return le_get_bond_dev_num();
}

bool BW16BLETouch::clearBonds() {
    if (!running) return false;
    clearGestureState(false);
    if (isLinkConnectedRaw()) {
        if (touching) {
            release();
            delay(60);
        }
        if (BLE.configConnection()->disconnect(0)) {
            const unsigned long start = millis();
            while (BLE.connected(0) && millis() - start < 1000) delay(10);
        }
    }
    touching = false;
    resetLinkTracking();
    le_bond_clear_all_keys();
    return le_get_bond_dev_num() == 0;
}

void BW16BLETouch::end() {
    if (!running) return;
    clearGestureState(false);
    if (isLinkConnectedRaw()) {
        if (touching) {
            release();
            delay(60);
        }
        if (BLE.configConnection()->disconnect(0)) {
            const unsigned long start = millis();
            while (BLE.connected(0) && millis() - start < 1000) delay(10);
        }
    }
    BLE.deinit(); // Includes BLE.end().
    touching = running = false;
    resetLinkTracking();
}

bool BW16BLETouch::setScreenResolution(uint16_t w, uint16_t h) {
    if (!w || !h || w > 32768 || h > 32768 || (isConnected() && touching) || isGestureActiveRaw()) {
        return false;
    }
    width = w;
    height = h;
    return true;
}

bool BW16BLETouch::setRotation(uint16_t degrees) {
    if (degrees != 0 && degrees != 90 && degrees != 180 && degrees != 270) return false;
    if ((isConnected() && touching) || isGestureActiveRaw()) return false;
    rotation = degrees;
    return true;
}

bool BW16BLETouch::press(int32_t x, int32_t y, Units units) {
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    Point p;
    return isConnected() && !touching && !isGestureActiveRaw() &&
           mapPoint(x, y, units, p) && sendPoint(p, true, epoch);
}

bool BW16BLETouch::moveTo(int32_t x, int32_t y, Units units) {
    Point p;
    return isConnected() && touching && !isGestureActiveRaw() &&
           mapPoint(x, y, units, p) && sendPoint(p, true, contactEpoch);
}

bool BW16BLETouch::release() {
    return isConnected() && touching && !isGestureActiveRaw() &&
           sendPoint(last, false, contactEpoch);
}

bool BW16BLETouch::startTap(int32_t x, int32_t y, uint16_t holdMs, Units units) {
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    Point p;
    return isConnected() && !touching && !isGestureActiveRaw() &&
           mapPoint(x, y, units, p) && startSingleHoldInternal(p, holdMs, epoch);
}

bool BW16BLETouch::startDoubleTap(int32_t x, int32_t y, uint16_t intervalMs, Units units) {
    const uint32_t epoch = linkEpoch.load(std::memory_order_acquire);
    Point p;
    return isConnected() && !touching && !isGestureActiveRaw() &&
           mapPoint(x, y, units, p) && startDoubleTapInternal(p, intervalMs, epoch);
}

bool BW16BLETouch::startLongPress(int32_t x, int32_t y, uint16_t holdMs, Units units) {
    return startTap(x, y, holdMs, units);
}

bool BW16BLETouch::startSwipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                              uint16_t durationMs, uint16_t steps, Units units, Easing easing) {
    return startLongPressDrag(x1, y1, x2, y2, 0, durationMs, steps, units, easing);
}

bool BW16BLETouch::startLongPressDrag(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                      uint16_t holdMs, uint16_t durationMs, uint16_t steps,
                                      Units units, Easing easing) {
    const PathPoint points[2] = {
        {x1, y1, 0, holdMs},
        {x2, y2, durationMs, 0}
    };
    return startPathInternal(points, 2, steps, units, easing, false);
}

bool BW16BLETouch::startSwipePath(const PathPoint* points, size_t count,
                                  uint16_t stepsPerSegment, Units units, Easing easing) {
    return startPathInternal(points, count, stepsPerSegment, units, easing, false);
}

bool BW16BLETouch::update() {
    isConnected();
    return stepGesture(millis());
}

bool BW16BLETouch::cancel() {
    if (!isGestureActiveRaw()) return false;
    if (touching) {
        sendPoint(last, false, contactEpoch);
    }
    clearGestureState(false);
    return true;
}

bool BW16BLETouch::isBusy() {
    return isGestureActiveRaw();
}

bool BW16BLETouch::tap(int32_t x, int32_t y, uint16_t holdMs, Units units) {
    return startTap(x, y, holdMs, units) && runBlockingGesture();
}

bool BW16BLETouch::doubleTap(int32_t x, int32_t y, uint16_t intervalMs, Units units) {
    return startDoubleTap(x, y, intervalMs, units) && runBlockingGesture();
}

bool BW16BLETouch::longPress(int32_t x, int32_t y, uint16_t holdMs, Units units) {
    return tap(x, y, holdMs, units);
}

bool BW16BLETouch::swipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                         uint16_t durationMs, uint16_t steps, Units units, Easing easing) {
    return longPressDrag(x1, y1, x2, y2, 0, durationMs, steps, units, easing);
}

bool BW16BLETouch::longPressDrag(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                 uint16_t holdMs, uint16_t durationMs, uint16_t steps,
                                 Units units, Easing easing) {
    return startLongPressDrag(x1, y1, x2, y2, holdMs, durationMs, steps, units, easing) &&
           runBlockingGesture();
}

bool BW16BLETouch::swipePath(const PathPoint* points, size_t count,
                             uint16_t stepsPerSegment, Units units, Easing easing) {
    return startPathInternal(points, count, stepsPerSegment, units, easing, true) &&
           runBlockingGesture();
}
