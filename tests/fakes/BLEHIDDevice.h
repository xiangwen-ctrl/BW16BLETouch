#pragma once

#include "BLEDevice.h"
#include <array>
#include <cassert>
#include <cstring>
#include <vector>

using Report = std::array<uint8_t, 13>;
extern std::vector<Report> reports;

struct FakeHid {
    void (*observe)(const Report&) = nullptr;
    int initCalls = 0;
    uint16_t hidBcd = 0;
    uint8_t hidCountry = 0;
    uint8_t hidFlags = 0;
    uint8_t battLevel = 0;
    int setBattCalls = 0;
    std::vector<uint8_t> reportMap;

    BLEService hidSvc;
    BLEService battSvc;
    BLEService disSvc;
    BLECharacteristic outputChr{BLEUUID(REPORT_CHAR_UUID), 1, 0x02, nullptr};
    BLECharacteristic inputChr{BLEUUID(REPORT_CHAR_UUID), 1, 0x01, nullptr};

    void init() {
        ++initCalls;
        hidSvc.reset();
        hidSvc.addCharacteristic(outputChr);
        hidSvc.addCharacteristic(inputChr);
    }
    void setNumInputReport(int n) { assert(n == 1); }
    void setNumOutputReport(int n) { assert(n == 1); }
    void setHidInfo(uint16_t bcd, uint8_t country, uint8_t flags) {
        hidBcd = bcd;
        hidCountry = country;
        hidFlags = flags;
    }
    void setReportMap(uint8_t* ptr, size_t len) {
        reportMap.assign(ptr, ptr + len);
    }
    void setModelString(const char*) {}
    void setManufacturerString(const char*) {}
    void setBattLevel(uint8_t level) {
        battLevel = level;
        ++setBattCalls;
    }
    BLEService& hidService() { return hidSvc; }
    BLEService& battService() { return battSvc; }
    BLEService& devInfoService() { return disSvc; }
    void inputReport(int id, uint8_t* bytes, size_t len) {
        Report report{};
        assert(id == 1 && len == report.size());
        std::memcpy(report.data(), bytes, len);
        reports.push_back(report);
        if (observe) observe(report);
    }
};
extern FakeHid BLEHIDDev;
