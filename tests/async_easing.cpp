#include "BW16BLETouch.h"
#include "BLEHIDDevice.h"
#include "gap_bond_le.h"
#include "gap_conn_le.h"
#include "gap_storage_le.h"
#include "profile_client.h"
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
using Point = Touch::PathPoint;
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
static unsigned axis(const Report& r, size_t i) { return r[i] + (r[i + 1] << 8); }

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

int main() {
    Touch touch;
    assert(touch.begin());
    linkUp = true;
    BLEHIDDev.observe = observed;

    // 1. Easing curves: exact endpoints, monotonicity, and speed profiles.
    const Easing curves[] = {Easing::Linear, Easing::EaseInOut, Easing::EaseIn, Easing::EaseOut};
    for (Easing easing : curves) {
        // Increasing coordinates.
        clear();
        assert(touch.swipe(1000, 2000, 11000, 22000, 200, 20, Touch::Units::Hid, easing));
        assert(reports.size() == 22);
        assert(axis(reports.front(), 2) == 1000 && axis(reports.front(), 4) == 2000);
        assert(axis(reports[20], 2) == 11000 && axis(reports[20], 4) == 22000);
        assert(axis(reports.back(), 2) == 11000 && axis(reports.back(), 4) == 22000);
        assert(reports.back()[0] == 0);
        for (size_t i = 1; i <= 20; ++i) {
            assert(reports[i][0] == 1);
            assert(axis(reports[i], 2) >= axis(reports[i - 1], 2));
            assert(axis(reports[i], 4) >= axis(reports[i - 1], 4));
        }

        // Decreasing coordinates.
        clear();
        assert(touch.swipe(20000, 30000, 5000, 1000, 200, 20, Touch::Units::Hid, easing));
        assert(reports.size() == 22);
        assert(axis(reports.front(), 2) == 20000 && axis(reports.front(), 4) == 30000);
        assert(axis(reports[20], 2) == 5000 && axis(reports[20], 4) == 1000);
        for (size_t i = 1; i <= 20; ++i) {
            assert(axis(reports[i], 2) <= axis(reports[i - 1], 2));
            assert(axis(reports[i], 4) <= axis(reports[i - 1], 4));
        }
    }

    // Verify speed profiles (displacement in first half vs second half and quarters).
    clear();
    assert(touch.swipe(0, 0, 10000, 0, 200, 20, Touch::Units::Hid, Easing::EaseIn));
    assert(axis(reports[10], 2) == 2500); // t=0.5 -> t^2 = 0.25
    assert(axis(reports[10], 2) < 10000 - axis(reports[10], 2));

    clear();
    assert(touch.swipe(0, 0, 10000, 0, 200, 20, Touch::Units::Hid, Easing::EaseOut));
    assert(axis(reports[10], 2) == 7500); // t=0.5 -> t*(2-t) = 0.75
    assert(axis(reports[10], 2) > 10000 - axis(reports[10], 2));

    clear();
    assert(touch.swipe(0, 0, 16000, 0, 200, 20, Touch::Units::Hid, Easing::EaseInOut));
    assert(axis(reports[10], 2) == 8000); // Symmetric midpoint: 3*0.25 - 2*0.125 = 0.5
    const unsigned q1 = axis(reports[5], 2);                       // t=0.25 -> 0.15625 * 16000 = 2500
    const unsigned mid = axis(reports[15], 2) - axis(reports[5], 2); // 0.6875 * 16000 = 11000
    const unsigned q4 = 16000 - axis(reports[15], 2);              // 0.15625 * 16000 = 2500
    assert(q1 == 2500 && mid == 11000 && q4 == 2500);
    assert(q1 < mid && q4 < mid && q1 == q4);

    // Invalid easing enum cast is rejected with zero reports.
    clear();
    const Easing badEasing = static_cast<Easing>(99);
    assert(!touch.swipe(0, 0, 1000, 1000, 100, 10, Touch::Units::Hid, badEasing));
    assert(!touch.startSwipe(0, 0, 1000, 1000, 100, 10, Touch::Units::Hid, badEasing));
    assert(reports.empty() && !touch.isBusy());

    // 2. Exact frame & timestamp equivalence between blocking and non-blocking APIs.
    assert(touch.setScreenResolution(1080, 2400));
    assert(touch.setRotation(90));

    // Tap equivalence.
    clear();
    unsigned long t0 = nowMs;
    assert(touch.tapPixel(540, 1200, 75));
    auto expectedReports = reports;
    auto expectedRelTimes = reportTimes;
    for (auto& ts : expectedRelTimes) ts -= t0;

    clear();
    t0 = nowMs;
    assert(touch.startTapPixel(540, 1200, 75));
    assert(touch.isBusy());
    driveToCompletion(touch);
    assert(reports == expectedReports);
    assert(reportTimes.size() == expectedRelTimes.size());
    for (size_t i = 0; i < reportTimes.size(); ++i) {
        assert(reportTimes[i] - t0 == expectedRelTimes[i]);
    }

    // Zero-hold tap works in both blocking and async modes.
    clear();
    assert(touch.tap(100, 200, 0));
    assert(reports.size() == 2 && reports[0][0] == 1 && reports[1][0] == 0);
    clear();
    assert(touch.startTap(100, 200, 0));
    assert(touch.isBusy());
    assert(!touch.update());
    assert(!touch.isBusy());
    assert(reports.size() == 2 && reports[0][0] == 1 && reports[1][0] == 0);

    // DoubleTap equivalence.
    clear();
    t0 = nowMs;
    assert(touch.doubleTapPixel(300, 400, 110));
    expectedReports = reports;
    expectedRelTimes = reportTimes;
    for (auto& ts : expectedRelTimes) ts -= t0;

    clear();
    t0 = nowMs;
    assert(touch.startDoubleTapPixel(300, 400, 110));
    driveToCompletion(touch);
    assert(reports == expectedReports);
    for (size_t i = 0; i < reportTimes.size(); ++i) {
        assert(reportTimes[i] - t0 == expectedRelTimes[i]);
    }

    // LongPressDrag + EaseInOut equivalence.
    clear();
    t0 = nowMs;
    assert(touch.longPressDragPixel(100, 200, 900, 1800, 120, 200, 20, Easing::EaseInOut));
    expectedReports = reports;
    expectedRelTimes = reportTimes;
    for (auto& ts : expectedRelTimes) ts -= t0;

    clear();
    t0 = nowMs;
    assert(touch.startLongPressDragPixel(100, 200, 900, 1800, 120, 200, 20, Easing::EaseInOut));
    driveToCompletion(touch);
    assert(reports == expectedReports);
    for (size_t i = 0; i < reportTimes.size(); ++i) {
        assert(reportTimes[i] - t0 == expectedRelTimes[i]);
    }

    // SwipePath + EaseOut equivalence AND caller buffer mutation safety.
    Point route[] = {{180, 1500, 0, 80}, {820, 1450, 100, 60}, {350, 900, 150, 30}};
    clear();
    t0 = nowMs;
    assert(touch.swipePathPixel(route, 3, 10, Easing::EaseOut));
    expectedReports = reports;
    expectedRelTimes = reportTimes;
    for (auto& ts : expectedRelTimes) ts -= t0;

    Point mutableRoute[] = {{180, 1500, 0, 80}, {820, 1450, 100, 60}, {350, 900, 150, 30}};
    clear();
    t0 = nowMs;
    assert(touch.startSwipePathPixel(mutableRoute, 3, 10, Easing::EaseOut));
    // Overwrite caller buffer immediately; async engine must use its internal copy.
    for (size_t i = 0; i < 3; ++i) mutableRoute[i] = {0, 0, 0, 0};
    driveToCompletion(touch);
    assert(reports == expectedReports);
    for (size_t i = 0; i < reportTimes.size(); ++i) {
        assert(reportTimes[i] - t0 == expectedRelTimes[i]);
    }

    // 3. Waypoint capacity: async rejects > maxAsyncPathPoints, blocking still accepts > 16.
    assert(touch.setRotation(0));
    std::vector<Point> longRoute(Touch::maxAsyncPathPoints + 4);
    for (size_t i = 0; i < longRoute.size(); ++i) {
        longRoute[i] = {int32_t(i * 1000), int32_t(i * 500), uint16_t(i == 0 ? 0 : 10), 0};
    }
    clear();
    assert(!touch.startSwipePath(longRoute.data(), longRoute.size(), 2));
    assert(reports.empty() && !touch.isBusy());
    assert(touch.swipePath(longRoute.data(), longRoute.size(), 2));
    assert(reports.size() == 1 + (longRoute.size() - 1) * 2 + 1);
    assert(reports.back()[0] == 0);

    // 4. Mutual exclusion while isBusy().
    clear();
    assert(touch.startSwipe(100, 100, 10000, 10000, 200, 20));
    assert(touch.isBusy());
    assert(!touch.press(0, 0));
    assert(!touch.moveTo(500, 500));
    assert(!touch.release());
    assert(!touch.tap(500, 500));
    assert(!touch.startTap(500, 500));
    assert(!touch.setScreenResolution(800, 600));
    assert(!touch.setRotation(180));
    assert(reports.size() == 1);

    // 5. cancel() during Moving sends lift at last position and clears busy.
    nowMs += 50;
    assert(touch.update()); // Moves partway.
    const Report lastMove = reports.back();
    assert(lastMove[0] == 1);
    assert(touch.cancel());
    assert(!touch.isBusy());
    assert(!touch.cancel()); // Idempotent when idle.
    assert(reports.back()[0] == 0);
    assert(axis(reports.back(), 2) == axis(lastMove, 2));
    assert(axis(reports.back(), 4) == axis(lastMove, 4));
    // Immediately ready for a fresh gesture.
    assert(touch.tap(50, 60));

    // cancel() during Holding lifts cleanly.
    clear();
    assert(touch.startLongPress(200, 300, 500));
    nowMs += 100;
    assert(touch.update());
    assert(touch.cancel());
    assert(!touch.isBusy());
    assert(reports.size() == 2 && reports[0][0] == 1 && reports[1][0] == 0);

    // cancel() during DoubleTapGap must NOT send a spurious lift report.
    clear();
    assert(touch.startDoubleTap(200, 300, 120));
    nowMs += 60;
    assert(touch.update()); // First tap lifted, now in gap.
    assert(reports.size() == 2 && reports[1][0] == 0);
    assert(!touch.setRotation(90)); // Still busy during gap.
    assert(touch.cancel());
    assert(!touch.isBusy());
    assert(reports.size() == 2); // No extra lift.
    assert(touch.setRotation(90));
    assert(touch.setRotation(0));

    // cancel() during DoubleTapHold2 sends lift cleanly.
    clear();
    assert(touch.startDoubleTap(200, 300, 120));
    nowMs += 60;
    assert(touch.update());
    nowMs += 120;
    assert(touch.update()); // Second press sent.
    assert(reports.size() == 3 && reports[2][0] == 1);
    assert(touch.cancel());
    assert(reports.size() == 4 && reports[3][0] == 0);

    // 6. Disconnect mid-async-gesture invalidates state with no continuation on new link.
    clear();
    assert(touch.startSwipe(0, 0, 10000, 10000, 200, 20));
    nowMs += 40;
    assert(touch.update());
    const size_t beforeDrop = reports.size();
    dropAndReconnect();
    assert(!touch.isBusy());
    assert(!touch.cancel());
    assert(!touch.update());
    assert(reports.size() == beforeDrop); // Zero reports emitted on new link.
    assert(touch.startTap(400, 500, 30));
    driveToCompletion(touch);
    assert(reports.size() == beforeDrop + 2);

    // 7. Overdue stall catch-up emits one report per update without burst flooding,
    //    and preserves final waypoint and hold.
    clear();
    const Point stallPath[] = {{0, 0, 0, 0}, {10000, 0, 100, 50}};
    assert(touch.startSwipePath(stallPath, 2, 10)); // 10 ms per step.
    assert(reports.size() == 1);
    nowMs += 35; // Steps 1, 2, 3 overdue -> emit single report at step 3 (x=3000).
    assert(touch.update());
    assert(reports.size() == 2 && axis(reports.back(), 2) == 3000);
    nowMs += 90; // Jumps past step 10 (100 ms), lands at end waypoint & begins 50 ms hold.
    assert(touch.update());
    assert(reports.size() == 3 && reports.back()[0] == 1 && axis(reports.back(), 2) == 10000);
    nowMs += 49;
    assert(touch.update()); // Still holding.
    nowMs += 1;
    assert(!touch.update()); // Hold finished -> released.
    assert(reports.size() == 4 && reports.back()[0] == 0 && axis(reports.back(), 2) == 10000);

    // 8. end() and clearBonds() while busy lift contact and clear async state.
    clear();
    fakeGap().bondNum = 1;
    assert(touch.startLongPress(1000, 2000, 500));
    assert(touch.isBusy());
    assert(touch.clearBonds());
    assert(!touch.isBusy());
    assert(reports.size() == 2 && reports[1][0] == 0);

    linkUp = true;
    clear();
    assert(touch.startSwipe(100, 100, 5000, 5000, 200, 10));
    assert(touch.isBusy());
    touch.end();
    assert(!touch.isBusy());
    assert(reports.size() == 2 && reports[1][0] == 0);

    // 9. Idle update() drives auto low-latency interval negotiation when ready.
    assert(touch.begin());
    linkUp = true;
    fakeGap().secLevel = GAP_SEC_LEVEL_SC_UNAUTHEN;
    fakeGap().connIntervalUnits = 24; // 30 ms
    fakeGap().updateParamCalls = 0;
    BLEHIDDev.inputChr.simulateCccd(0, GATT_CLIENT_CHAR_CONFIG_NOTIFY);
    assert(!touch.update()); // Marks readySeenMs.
    assert(fakeGap().updateParamCalls == 0);
    nowMs += 600;
    assert(!touch.update()); // Triggers low-latency update.
    assert(fakeGap().updateParamCalls == 1);

    std::puts("Async gesture engine and easing curve tests passed");
}
