#pragma once

#include <stdint.h>
#include <string.h>

extern unsigned long nowMs;
extern bool linkUp;
extern bool stackReady;
inline unsigned long millis() { return nowMs; }
void delay(unsigned long ms);

#define HID_SERVICE_UUID "1812"
#define REPORT_CHAR_UUID "2A4D"
#define MAX_NUM_CHARS 15
#define GAP_BD_ADDR_LEN 6
#define GATT_CLIENT_CHAR_CONFIG_NOTIFY 0x0001
#define GATT_CHAR_PROP_READ 0x02
#define GATT_PERM_READ_ENCRYPTED_REQ 0x0004

const int GAP_GATT_APPEARANCE_HUMAN_INTERFACE_DEVICE = 0x03C0;
const uint8_t GAP_ADTYPE_FLAGS_LIMITED = 0x01;
const uint8_t GAP_ADTYPE_FLAGS_GENERAL = 0x02;
const uint8_t GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED = 0x04;
const uint16_t GAP_AUTHEN_BIT_NONE = 0x0000;
const uint16_t GAP_AUTHEN_BIT_BONDING_FLAG = 0x0001;
const uint16_t GAP_AUTHEN_BIT_SC_FLAG = 0x0008;
const uint8_t GAP_IO_CAP_NO_INPUT_NO_OUTPUT = 0x03;

struct FakeGapState {
    uint8_t secLevel = 0;          // GAP_SEC_LEVEL_NO
    uint16_t connIntervalUnits = 12; // 15.0 ms default
    uint8_t bondNum = 0;
    bool hasBondedCccd = false;
    bool updateParamShouldFail = false;
    int updateParamCalls = 0;
    uint16_t lastMinUnits = 0;
    uint16_t lastMaxUnits = 0;
    uint16_t lastLatency = 0;
    uint16_t lastTimeout = 0;
    uint16_t lastCeMin = 0;
    uint16_t lastCeMax = 0;
    int clearBondsCalls = 0;
    uint8_t lastAdvFlags = 0;
    uint16_t advMinMs = 0;
    uint16_t advMaxMs = 0;
    uint16_t authFlags = 0;
    uint8_t ioCap = 0xFF;
    bool secReqEnable = false;
    uint16_t secReqFlags = 0;
    int connectedZeroCalls = 0;
    int disconnectZeroCalls = 0;
};

inline FakeGapState& fakeGap() {
    static FakeGapState state;
    return state;
}

struct BLEUUID {
    const char* value;
    explicit BLEUUID(const char* v = "") : value(v ? v : "") {}
    bool operator==(const BLEUUID& other) const { return strcmp(value, other.value) == 0; }
};

struct BLEAdvertData {
    uint8_t flags = 0;
    void addFlags(uint8_t f = (GAP_ADTYPE_FLAGS_LIMITED | GAP_ADTYPE_FLAGS_BREDR_NOT_SUPPORTED)) {
        flags = f;
    }
    void addCompleteName(const char*) {}
    void addAppearance(int) {}
    void addCompleteServices(BLEUUID) {}
};

struct BLECharacteristic {
    BLEUUID uuid;
    uint8_t reportId;
    uint8_t reportType;
    void (*cccdCb)(BLECharacteristic*, uint8_t, uint16_t);
    uint8_t properties = 0;
    uint32_t permissions = 0;
    uint16_t bufLen = 20;
    uint8_t data8 = 0;

    BLECharacteristic(BLEUUID u = BLEUUID(), uint8_t id = 0, uint8_t type = 0,
                      void (*cb)(BLECharacteristic*, uint8_t, uint16_t) = nullptr)
        : uuid(u), reportId(id), reportType(type), cccdCb(cb) {}
    explicit BLECharacteristic(const char* u)
        : uuid(u), reportId(0), reportType(0), cccdCb(nullptr) {}

    BLEUUID getUUID() const { return uuid; }
    uint8_t getReportRefID() const { return reportId; }
    uint8_t getReportRefType() const { return reportType; }
    void setProperties(uint8_t p) { properties = p; }
    void setPermissions(uint32_t p) { permissions = p; }
    void setBufferLen(uint16_t len) { bufLen = len; }
    bool writeData8(uint8_t v) { data8 = v; return true; }
    uint8_t readData8() const { return data8; }
    void setReportRefDescriptor(uint8_t id, uint8_t type) {
        reportId = id;
        reportType = type;
    }
    void setCCCDCallback(void (*cb)(BLECharacteristic*, uint8_t, uint16_t)) { cccdCb = cb; }
    void simulateCccd(uint8_t connId, uint16_t bits) {
        if (cccdCb) cccdCb(this, connId, bits);
    }
};

struct BLEService {
    BLECharacteristic* chars[MAX_NUM_CHARS] = {};
    uint8_t count = 0;
    void reset() { count = 0; }
    void addCharacteristic(BLECharacteristic& c) {
        if (count < MAX_NUM_CHARS) chars[count++] = &c;
    }
    BLECharacteristic* getCharacteristic(uint8_t idx) {
        return idx < count ? chars[idx] : nullptr;
    }
};

struct FakeBLE {
    FakeBLE* configConnection() { return this; }
    FakeBLE* configAdvert() { return this; }
    FakeBLE* configSecurity() { return this; }
    bool disconnect(uint8_t connId = 0) {
        if (connId == 0) ++fakeGap().disconnectZeroCalls;
        linkUp = false;
        return true;
    }
    bool connected(uint8_t connId = 0) {
        if (connId == 0) ++fakeGap().connectedZeroCalls;
        return linkUp;
    }
    void init() {}
    void deinit() { stackReady = false; }
    void setMinInterval(uint16_t ms) { fakeGap().advMinMs = ms; }
    void setMaxInterval(uint16_t ms) { fakeGap().advMaxMs = ms; }
    void setPairable(bool) {}
    void setAuthFlags(uint16_t f) { fakeGap().authFlags = f; }
    void setIOCapability(uint8_t cap) { fakeGap().ioCap = cap; }
    void setSecReqEnable(bool en) { fakeGap().secReqEnable = en; }
    void setSecReqFlags(uint16_t f) { fakeGap().secReqFlags = f; }
    void configServer(int) {}
    void addService(BLEService&) {}
    void setDeviceAppearance(int) {}
    void setDeviceName(const char*) {}
    void setAdvData(BLEAdvertData adv) { fakeGap().lastAdvFlags = adv.flags; }
    void beginPeripheral() { stackReady = true; }
};
extern FakeBLE BLE;
