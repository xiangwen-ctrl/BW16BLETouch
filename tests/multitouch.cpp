#include "BW16BLETouch.h"
#include "BLEHIDDevice.h"
#include "gap_bond_le.h"
#include "gap_conn_le.h"
#include "gap_storage_le.h"
#include "profile_client.h"
#include <cmath>
#include <cstdio>
#include <vector>

FakeBLE BLE;
FakeHid BLEHIDDev;
const T_FUN_CLIENT_CBS* registeredClient = nullptr;
bool linkUp = false;
bool stackReady = false;
unsigned long nowMs = 0;
unsigned long reconnectAt = 0;
std::vector<Report> reports;
std::vector<unsigned long> reportTimes;

using Touch = BW16BLETouch;
using Easing = Touch::Easing;

void delay(unsigned long ms) {
    nowMs += ms;
    if (reconnectAt && nowMs >= reconnectAt) {
        reconnectAt = 0;
        linkUp = false;
        if (registeredClient && registeredClient->disconnect_cb) {
            registeredClient->disconnect_cb(0);
        }
        linkUp = true;
    }
}

static void observed(const Report&) { reportTimes.push_back(nowMs); }
static void clear() { reports.clear(); reportTimes.clear(); }

static uint8_t slotTip(const Report& r, uint8_t slot) { return r[slot * 6 + 0]; }
static uint8_t slotId(const Report& r, uint8_t slot) { return r[slot * 6 + 1]; }
static unsigned slotX(const Report& r, uint8_t slot) {
    return unsigned(r[slot * 6 + 2]) | (unsigned(r[slot * 6 + 3]) << 8);
}
static unsigned slotY(const Report& r, uint8_t slot) {
    return unsigned(r[slot * 6 + 4]) | (unsigned(r[slot * 6 + 5]) << 8);
}
static uint8_t contactCount(const Report& r) { return r[12]; }

static void dropAndReconnect() {
    linkUp = false;
    if (registeredClient && registeredClient->disconnect_cb) {
        registeredClient->disconnect_cb(0);
    }
    linkUp = true;
}

static void driveToCompletion(Touch& touch, unsigned long stepMs = 1, unsigned long maxMs = 10000) {
    unsigned long waited = 0;
    while (touch.isBusy()) {
        assert(waited < maxMs);
        nowMs += stepMs;
        waited += stepMs;
        touch.update();
    }
    assert(!touch.update());
}

static bool containsBytes(const std::vector<uint8_t>& hay, const std::vector<uint8_t>& needle) {
    if (needle.empty() || hay.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (hay[i + j] != needle[j]) { match = false; break; }
        }
        if (match) return true;
    }
    return false;
}

int main() {
    Touch touch;
    assert(touch.begin());
    linkUp = true;
    BLEHIDDev.observe = observed;

    // 1. HID Report Map & Feature Report validation.
    assert(Touch::maxContacts == 2);
    assert(BLEHIDDev.reportMap.size() <= 230);
    // Count Finger logical collections (0x09 0x22 0xA1 0x02).
    int fingerCollections = 0;
    for (size_t i = 0; i + 4 <= BLEHIDDev.reportMap.size(); ++i) {
        if (BLEHIDDev.reportMap[i] == 0x09 && BLEHIDDev.reportMap[i + 1] == 0x22 &&
            BLEHIDDev.reportMap[i + 2] == 0xA1 && BLEHIDDev.reportMap[i + 3] == 0x02) {
            ++fingerCollections;
        }
    }
    assert(fingerCollections == 2);
    // Contact Count (0x09 0x54) with max 2 and Feature Report ID 2 Contact Count Maximum (0x09 0x55).
    assert(containsBytes(BLEHIDDev.reportMap, {0x09, 0x54, 0x15, 0x00, 0x25, 0x02}));
    assert(containsBytes(BLEHIDDev.reportMap, {0x85, 0x02, 0x09, 0x55, 0x15, 0x00, 0x25, 0x02,
                                               0x75, 0x08, 0x95, 0x01, 0xB1, 0x02}));

    // 2. Low-level multi-finger contact primitives.
    clear();
    assert(!touch.pressFinger(2, 100, 200)); // Invalid fingerId >= maxContacts.
    assert(!touch.moveFinger(2, 100, 200));
    assert(!touch.releaseFinger(2));
    assert(!touch.releaseAll());
    assert(reports.empty());

    // Press finger 0, then finger 1, move both independently, lift finger 0 first,
    // verify finger 1 packs into slot 0 with id=1 while alone, then lift finger 1.
    assert(touch.pressFinger(0, 1000, 2000));
    assert(reports.size() == 1);
    assert(contactCount(reports.back()) == 1 && slotTip(reports.back(), 0) == 1 &&
           slotId(reports.back(), 0) == 0 && slotX(reports.back(), 0) == 1000 &&
           slotY(reports.back(), 0) == 2000);
    assert(!touch.pressFinger(0, 1100, 2100)); // Finger 0 already down.
    assert(!touch.tap(500, 500));             // Timed gesture rejected while any finger down.
    assert(!touch.pinch(16000, 16000, 2000, 6000));

    assert(touch.pressFinger(1, 5000, 6000));
    assert(reports.size() == 2);
    assert(contactCount(reports.back()) == 2);
    assert(slotTip(reports.back(), 0) == 1 && slotId(reports.back(), 0) == 0 &&
           slotX(reports.back(), 0) == 1000 && slotY(reports.back(), 0) == 2000);
    assert(slotTip(reports.back(), 1) == 1 && slotId(reports.back(), 1) == 1 &&
           slotX(reports.back(), 1) == 5000 && slotY(reports.back(), 1) == 6000);

    assert(touch.moveFinger(1, 7000, 8000));
    assert(contactCount(reports.back()) == 2);
    assert(slotX(reports.back(), 0) == 1000 && slotX(reports.back(), 1) == 7000);

    assert(touch.releaseFinger(0)); // Finger 0 lifts while finger 1 remains down.
    assert(contactCount(reports.back()) == 2);
    assert(slotTip(reports.back(), 0) == 0 && slotId(reports.back(), 0) == 0);
    assert(slotTip(reports.back(), 1) == 1 && slotId(reports.back(), 1) == 1 &&
           slotX(reports.back(), 1) == 7000);

    // Move finger 1 alone -> packed into slot 0 with id=1 and contactCount=1.
    assert(touch.moveFinger(1, 9000, 10000));
    assert(contactCount(reports.back()) == 1);
    assert(slotTip(reports.back(), 0) == 1 && slotId(reports.back(), 0) == 1 &&
           slotX(reports.back(), 0) == 9000 && slotY(reports.back(), 0) == 10000);

    // Mapping changes rejected while finger 1 is down.
    assert(!touch.setRotation(90));
    assert(!touch.setScreenResolution(1080, 2400));

    assert(touch.releaseFinger(1));
    assert(contactCount(reports.back()) == 1);
    assert(slotTip(reports.back(), 0) == 0 && slotId(reports.back(), 0) == 1);
    assert(!touch.releaseAll());

    // Simultaneous releaseAll() lifts both fingers in one 13-byte frame.
    clear();
    assert(touch.press(1000, 1000));
    assert(touch.pressFinger(1, 3000, 3000));
    assert(touch.releaseAll());
    assert(reports.size() == 3);
    assert(contactCount(reports.back()) == 2);
    assert(slotTip(reports.back(), 0) == 0 && slotId(reports.back(), 0) == 0);
    assert(slotTip(reports.back(), 1) == 0 && slotId(reports.back(), 1) == 1);

    // Disconnect invalidates both fingers.
    assert(touch.press(1000, 1000) && touch.pressFinger(1, 3000, 3000));
    dropAndReconnect();
    assert(!touch.releaseAll() && !touch.releaseFinger(0) && !touch.releaseFinger(1));
    assert(touch.pressFinger(1, 2000, 2000) && touch.releaseAll());

    // 3. Pinch validation, zoom-in, zoom-out, easing, and pixel/rotation mapping.
    clear();
    assert(!touch.pinch(16000, 16000, 0, 4000));      // Zero startSpan.
    assert(!touch.pinch(16000, 16000, 4000, 0));      // Zero endSpan.
    assert(!touch.pinch(16000, 16000, -100, 4000));   // Negative span.
    assert(!touch.pinch(500, 16000, 2000, 4000));     // Left finger < 0.
    assert(!touch.pinch(32000, 16000, 2000, 4000));   // Right finger > 32767.
    assert(!touch.pinch(16000, 16000, 2000, 6000, 10, 20)); // durationMs < steps.
    assert(!touch.pinch(16000, 16000, 2000, 6000, 200, 0)); // steps == 0.
    assert(reports.empty());

    // Zoom-in (spread): 4000 -> 12000 around (16000, 10000), EaseInOut.
    clear();
    assert(touch.pinch(16000, 10000, 4000, 12000, 200, 20, Touch::Units::Hid, Easing::EaseInOut));
    assert(reports.size() == 22);
    // Initial press: finger 0 at 14000, finger 1 at 18000 (span 4000).
    assert(contactCount(reports.front()) == 2);
    assert(slotTip(reports.front(), 0) == 1 && slotId(reports.front(), 0) == 0 &&
           slotX(reports.front(), 0) == 14000 && slotY(reports.front(), 0) == 10000);
    assert(slotTip(reports.front(), 1) == 1 && slotId(reports.front(), 1) == 1 &&
           slotX(reports.front(), 1) == 18000 && slotY(reports.front(), 1) == 10000);
    // Midpoint (step 10): exact half spread -> 12000 and 20000 (span 8000).
    assert(slotX(reports[10], 0) == 12000 && slotX(reports[10], 1) == 20000);
    // Final move (step 20): 10000 and 22000 (span 12000).
    assert(slotX(reports[20], 0) == 10000 && slotX(reports[20], 1) == 22000);
    // Monotonic expansion across all steps.
    for (size_t i = 1; i <= 20; ++i) {
        assert(contactCount(reports[i]) == 2);
        assert(slotTip(reports[i], 0) == 1 && slotTip(reports[i], 1) == 1);
        assert(slotX(reports[i], 0) <= slotX(reports[i - 1], 0));
        assert(slotX(reports[i], 1) >= slotX(reports[i - 1], 1));
    }
    // Final lift: both tip=0 in one frame at final coordinates.
    assert(contactCount(reports.back()) == 2);
    assert(slotTip(reports.back(), 0) == 0 && slotTip(reports.back(), 1) == 0);
    assert(slotX(reports.back(), 0) == 10000 && slotX(reports.back(), 1) == 22000);

    // Zoom-out (contract): 12000 -> 4000.
    clear();
    assert(touch.pinch(16000, 10000, 12000, 4000, 200, 20, Touch::Units::Hid, Easing::Linear));
    assert(reports.size() == 22);
    assert(slotX(reports.front(), 0) == 10000 && slotX(reports.front(), 1) == 22000);
    assert(slotX(reports[20], 0) == 14000 && slotX(reports[20], 1) == 18000);
    assert(slotTip(reports.back(), 0) == 0 && slotTip(reports.back(), 1) == 0);

    // 4. Two-finger parallel swipe: vertical, horizontal, diagonal, and stationary.
    clear();
    assert(!touch.twoFingerSwipe(5000, 10000, 5000, 20000, 0));     // Zero span.
    assert(!touch.twoFingerSwipe(100, 10000, 100, 20000, 2000));    // Left finger < 0.
    assert(reports.empty());

    // Vertical upward swipe -> fingers spaced horizontally.
    clear();
    assert(touch.twoFingerSwipe(16000, 24000, 16000, 8000, 4000, 200, 20));
    assert(reports.size() == 22);
    assert(slotX(reports.front(), 0) == 14000 && slotY(reports.front(), 0) == 24000);
    assert(slotX(reports.front(), 1) == 18000 && slotY(reports.front(), 1) == 24000);
    assert(slotX(reports[20], 0) == 14000 && slotY(reports[20], 0) == 8000);
    assert(slotX(reports[20], 1) == 18000 && slotY(reports[20], 1) == 8000);
    for (size_t i = 0; i <= 20; ++i) {
        assert(slotX(reports[i], 1) - slotX(reports[i], 0) == 4000);
        assert(slotY(reports[i], 0) == slotY(reports[i], 1));
    }

    // Horizontal swipe -> fingers spaced vertically.
    clear();
    assert(touch.twoFingerSwipe(8000, 16000, 24000, 16000, 4000, 200, 20));
    assert(slotX(reports.front(), 0) == 8000 && slotY(reports.front(), 0) == 14000);
    assert(slotX(reports.front(), 1) == 8000 && slotY(reports.front(), 1) == 18000);
    assert(slotX(reports[20], 0) == 24000 && slotY(reports[20], 0) == 14000);
    assert(slotX(reports[20], 1) == 24000 && slotY(reports[20], 1) == 18000);

    // Diagonal swipe -> fingers spaced perpendicular to motion and stay parallel.
    clear();
    assert(touch.twoFingerSwipe(10000, 10000, 20000, 20000, 4000, 200, 20));
    const int dx0 = int(slotX(reports.front(), 1)) - int(slotX(reports.front(), 0));
    const int dy0 = int(slotY(reports.front(), 1)) - int(slotY(reports.front(), 0));
    const int dxEnd = int(slotX(reports[20], 1)) - int(slotX(reports[20], 0));
    const int dyEnd = int(slotY(reports[20], 1)) - int(slotY(reports[20], 0));
    assert(dx0 == dxEnd && dy0 == dyEnd);
    const double spanActual = std::hypot(double(dx0), double(dy0));
    assert(std::fabs(spanActual - 4000.0) < 4.0);
    // Dot product with (1, 1) motion vector is near 0 (perpendicular).
    assert(std::abs(dx0 + dy0) <= 2);

    // 5. Pixel + rotation equivalence & blocking vs non-blocking equivalence.
    assert(touch.setScreenResolution(1080, 2400));
    for (uint16_t rot : {uint16_t(0), uint16_t(90), uint16_t(180), uint16_t(270)}) {
        assert(touch.setRotation(rot));

        clear();
        unsigned long t0 = nowMs;
        assert(touch.pinchPixel(540, 1200, 200, 700, 200, 20, Easing::EaseInOut));
        auto expected = reports;
        auto expectedTimes = reportTimes;
        for (auto& ts : expectedTimes) ts -= t0;

        clear();
        t0 = nowMs;
        assert(touch.startPinchPixel(540, 1200, 200, 700, 200, 20, Easing::EaseInOut));
        assert(touch.isBusy());
        driveToCompletion(touch);
        assert(reports == expected);
        assert(reportTimes.size() == expectedTimes.size());
        for (size_t i = 0; i < reportTimes.size(); ++i) {
            assert(reportTimes[i] - t0 == expectedTimes[i]);
        }

        clear();
        t0 = nowMs;
        assert(touch.twoFingerSwipePixel(540, 1800, 540, 600, 240, 200, 20, Easing::EaseOut));
        expected = reports;
        expectedTimes = reportTimes;
        for (auto& ts : expectedTimes) ts -= t0;

        clear();
        t0 = nowMs;
        assert(touch.startTwoFingerSwipePixel(540, 1800, 540, 600, 240, 200, 20, Easing::EaseOut));
        driveToCompletion(touch);
        assert(reports == expected);
        for (size_t i = 0; i < reportTimes.size(); ++i) {
            assert(reportTimes[i] - t0 == expectedTimes[i]);
        }
    }
    assert(touch.setRotation(0));

    // 6. Mid-pinch cancel() lifts BOTH fingers simultaneously at current position.
    clear();
    assert(touch.startPinch(16000, 16000, 2000, 14000, 400, 20));
    assert(touch.isBusy());
    assert(!touch.pressFinger(0, 100, 100));
    assert(!touch.releaseAll());
    assert(!touch.setRotation(90));
    nowMs += 100;
    assert(touch.update());
    const Report mid = reports.back();
    assert(contactCount(mid) == 2 && slotTip(mid, 0) == 1 && slotTip(mid, 1) == 1);
    assert(touch.cancel());
    assert(!touch.isBusy());
    assert(contactCount(reports.back()) == 2);
    assert(slotTip(reports.back(), 0) == 0 && slotTip(reports.back(), 1) == 0);
    assert(slotX(reports.back(), 0) == slotX(mid, 0) && slotX(reports.back(), 1) == slotX(mid, 1));
    // Cleanly ready for next gesture.
    assert(touch.tap(1000, 1000));

    // 7. Disconnect mid-pinch invalidates state with no continuation on new link.
    clear();
    assert(touch.startTwoFingerSwipe(16000, 24000, 16000, 8000, 4000, 400, 20));
    nowMs += 80;
    assert(touch.update());
    const size_t beforeDrop = reports.size();
    dropAndReconnect();
    assert(!touch.isBusy() && !touch.cancel() && !touch.update());
    assert(reports.size() == beforeDrop);
    assert(touch.pinch(16000, 16000, 2000, 4000, 20, 2));

    // 8. end() and clearBonds() while two-finger gesture is busy release BOTH fingers.
    clear();
    fakeGap().bondNum = 1;
    assert(touch.startPinch(16000, 16000, 2000, 10000, 400, 20));
    assert(touch.clearBonds());
    assert(!touch.isBusy());
    assert(contactCount(reports.back()) == 2 &&
           slotTip(reports.back(), 0) == 0 && slotTip(reports.back(), 1) == 0);

    linkUp = true;
    clear();
    assert(touch.startTwoFingerSwipe(16000, 24000, 16000, 8000, 4000, 400, 20));
    touch.end();
    assert(!touch.isBusy());
    assert(contactCount(reports.back()) == 2 &&
           slotTip(reports.back(), 0) == 0 && slotTip(reports.back(), 1) == 0);

    std::puts("Two-finger multi-touch HID, pinch, swipe, cancel, and lifecycle tests passed");
}
