#include "BW16BLETouch.h"
#include "BLEHIDDevice.h"
#include "gap_bond_le.h"
#include "gap_conn_le.h"
#include "gap_storage_le.h"
#include "profile_client.h"
#include <cmath>
#include <cstdio>
#include <limits>

FakeBLE BLE;
FakeHid BLEHIDDev;
const T_FUN_CLIENT_CBS* registeredClient = nullptr;
bool linkUp = false;
bool stackReady = false;
unsigned long nowMs = 0;
std::vector<Report> reports;

void delay(unsigned long ms) { nowMs += ms; }

static void dropAndReconnect() {
    linkUp = false;
    if (registeredClient && registeredClient->disconnect_cb) {
        registeredClient->disconnect_cb(0);
    }
    linkUp = true;
}

static bool approx(float a, float b) { return std::fabs(a - b) < 0.001f; }

int main() {
    BW16BLETouch touch;

    // Pre-begin state checks.
    assert(!touch.isConnected());
    assert(!touch.isAuthenticated());
    assert(!touch.isReady());
    assert(approx(touch.connIntervalMs(), 0.0f));
    assert(!touch.requestConnInterval());
    assert(touch.bondCount() == 0);
    assert(!touch.clearBonds());

    // Battery level can be set before begin() and rejects > 100.
    assert(!touch.setBatteryLevel(101));
    assert(touch.setBatteryLevel(85));
    assert(BLEHIDDev.setBattCalls == 0);

    assert(touch.begin("BW16 Touch", "BW16BLETouch"));
    assert(BLEHIDDev.initCalls == 1);
    assert(BLEHIDDev.hidBcd == 0x0111 && BLEHIDDev.hidCountry == 0x00 && BLEHIDDev.hidFlags == 0x03);
    assert(BLEHIDDev.battLevel == 85 && BLEHIDDev.setBattCalls == 1);
    assert(fakeGap().lastAdvFlags == (GAP_ADTYPE_FLAGS_GENERAL | GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED));
    assert(fakeGap().advMinMs == 20 && fakeGap().advMaxMs == 40);
    assert(fakeGap().authFlags == (GAP_AUTHEN_BIT_BONDING_FLAG | GAP_AUTHEN_BIT_SC_FLAG));
    assert(fakeGap().ioCap == GAP_IO_CAP_NO_INPUT_NO_OUTPUT);
    assert(fakeGap().secReqEnable && fakeGap().secReqFlags == fakeGap().authFlags);
    assert(BLEHIDDev.inputChr.cccdCb != nullptr);
    assert(!BLEHIDDev.reportMap.empty() && BLEHIDDev.reportMap.size() <= 230);
    // Verify Feature Report ID 2 (Contact Count Maximum = 2) is registered on HID service.
    BLECharacteristic* featureChr = nullptr;
    for (uint8_t i = 0; i < MAX_NUM_CHARS; ++i) {
        BLECharacteristic* c = BLEHIDDev.hidService().getCharacteristic(i);
        if (!c) break;
        if (c->getUUID() == BLEUUID(REPORT_CHAR_UUID) &&
            c->getReportRefID() == 2 && c->getReportRefType() == 0x03) {
            featureChr = c;
            break;
        }
    }
    assert(featureChr != nullptr);
    assert(featureChr->readData8() == BW16BLETouch::maxContacts);
    assert(featureChr->properties == GATT_CHAR_PROP_READ);
    assert(featureChr->permissions == GATT_PERM_READ_ENCRYPTED_REQ);
    assert(touch.setBatteryLevel(100) && BLEHIDDev.battLevel == 100);

    // Unencrypted link: connected, not authenticated, not ready, no auto conn update.
    linkUp = true;
    fakeGap().secLevel = GAP_SEC_LEVEL_NO;
    fakeGap().connIntervalUnits = 39; // 48.75 ms
    fakeGap().updateParamCalls = 0;
    assert(touch.isConnected());
    assert(!touch.isAuthenticated());
    assert(!touch.isReady());
    assert(approx(touch.connIntervalMs(), 48.75f));
    assert(fakeGap().updateParamCalls == 0);

    // Encrypted via Just Works (legacy or LE SC), but CCCD not subscribed yet.
    fakeGap().secLevel = GAP_SEC_LEVEL_SC_UNAUTHEN;
    assert(touch.isAuthenticated());
    assert(!touch.isReady());
    assert(fakeGap().updateParamCalls == 0);

    // Host subscribes HID input notifications -> isReady() becomes true.
    // Auto low-latency update waits 600 ms for Android GATT/HID discovery to settle.
    BLEHIDDev.inputChr.simulateCccd(0, GATT_CLIENT_CHAR_CONFIG_NOTIFY);
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == 0);
    nowMs += 599;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == 0);
    nowMs += 1;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == 1);
    assert(fakeGap().lastMinUnits == 6 && fakeGap().lastMaxUnits == 12);
    assert(fakeGap().lastLatency == 0 && fakeGap().lastTimeout == 400);
    assert(approx(touch.connIntervalMs(), 7.5f));

    // Repeated polls in the same epoch must not spam le_update_conn_param once settled <= 15 ms.
    nowMs += 5000;
    assert(touch.isConnected() && touch.isReady());
    assert(fakeGap().updateParamCalls == 1);

    // Host unsubscribes -> isReady() drops to false while still authenticated.
    BLEHIDDev.inputChr.simulateCccd(0, 0x0000);
    assert(touch.isAuthenticated());
    assert(!touch.isReady());

    // Manual connection interval validation and negotiation (and user override suppression).
    assert(!touch.requestConnInterval(7.4f, 15.0f));
    assert(!touch.requestConnInterval(15.0f, 7.5f));
    assert(!touch.requestConnInterval(7.5f, 4001.0f));
    assert(!touch.requestConnInterval(std::numeric_limits<float>::quiet_NaN(), 15.0f));
    assert(!touch.requestConnInterval(7.5f, 15.0f, 500, 4000));
    assert(!touch.requestConnInterval(7.5f, 15.0f, 0, 99));
    assert(!touch.requestConnInterval(7.5f, 15.0f, 0, 32001));
    assert(!touch.requestConnInterval(100.0f, 100.0f, 0, 200)); // Spec requires timeout > 200 ms.
    assert(touch.requestConnInterval(11.25f, 11.25f, 0, 4000));
    assert(fakeGap().lastMinUnits == 9 && fakeGap().lastMaxUnits == 9);
    assert(approx(touch.connIntervalMs(), 11.25f));

    // Bonded reconnect: real stack may restore CCCD without firing callback immediately.
    fakeGap().bondNum = 1;
    fakeGap().hasBondedCccd = true;
    fakeGap().connIntervalUnits = 24; // 30.0 ms
    fakeGap().secLevel = GAP_SEC_LEVEL_UNAUTHEN;
    dropAndReconnect();
    assert(touch.isAuthenticated());
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == 2); // Not fired yet before 600 ms settle.
    nowMs += 600;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == 3); // Auto low-latency fired for new epoch.
    assert(approx(touch.connIntervalMs(), 7.5f));

    // Explicit unsubscribe on bonded reconnect overrides stored CCCD flag.
    BLEHIDDev.inputChr.simulateCccd(0, 0x0000);
    assert(!touch.isReady());

    // Failed auto-negotiation retries up to 3 times spaced 1000 ms apart.
    fakeGap().connIntervalUnits = 32; // 40.0 ms
    fakeGap().updateParamShouldFail = true;
    dropAndReconnect();
    const int beforeRetry = fakeGap().updateParamCalls;
    assert(touch.isReady());
    nowMs += 600;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == beforeRetry + 1);
    nowMs += 500;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == beforeRetry + 1); // Throttled (< 1000 ms).
    nowMs += 500;
    fakeGap().updateParamShouldFail = false;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == beforeRetry + 2);
    assert(approx(touch.connIntervalMs(), 7.5f));

    // Explicit user requestConnInterval() suppresses auto low-latency for that connection.
    fakeGap().connIntervalUnits = 40; // 50.0 ms
    dropAndReconnect();
    const int beforeUser = fakeGap().updateParamCalls;
    assert(touch.isReady());
    assert(touch.requestConnInterval(30.0f, 50.0f, 0, 4000));
    assert(fakeGap().updateParamCalls == beforeUser + 1);
    nowMs += 5000;
    assert(touch.isReady());
    assert(fakeGap().updateParamCalls == beforeUser + 1); // No auto override.

    // Bond count and clearBonds() release active contact and disconnect link.
    assert(touch.bondCount() == 1);
    reports.clear();
    assert(touch.press(1000, 2000));
    assert(touch.clearBonds());
    assert(fakeGap().clearBondsCalls == 1);
    assert(touch.bondCount() == 0);
    assert(!touch.isConnected());
    assert(reports.size() == 2 && reports[0][0] == 1 && reports[1][0] == 0);

    // Repeated end() -> begin() lifecycle cycles must not re-init HID or lose observer.
    for (int cycle = 0; cycle < 10; ++cycle) {
        touch.end();
        assert(!touch.isConnected());
        assert(touch.bondCount() == 0);
        assert(!touch.clearBonds());
        assert(touch.begin());
        assert(BLEHIDDev.initCalls == 1);
    }
    linkUp = true;
    assert(touch.press(10, 20));
    dropAndReconnect();
    assert(!touch.release());
    assert(touch.tap(30, 40));

    std::puts("BLE security, readiness, conn interval, bond, and lifecycle tests passed");
}
