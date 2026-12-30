#include <BW16BLETouch.h>
#include <AmebaMDNS.h>
#include <FlashMemory.h>
#include <WiFi.h>
#include <sys/types.h>
#include <sys/time.h>
extern "C" {
#include <lwip/opt.h>
#if defined(__STRICT_ANSI__) && defined(IN_ADDR_T_DEFINED)
#undef IN_ADDR_T_DEFINED
#endif
#include <lwip/sockets.h>
#include <mDNS.h>
#include <sys_api.h>
}
#undef read
#undef write
#undef close
#undef connect
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Low-latency persistent TCP line-protocol touch controller (port 4211).
// Shares the same FlashMemory Wi-Fi config format as WiFiHttpControl.
// Configure Wi-Fi via Serial:  wifi <ssid> [password]

namespace {
const uint16_t kTcpPort = 4211;
const uint16_t kDiscoveryPort = 4210;
const uint32_t kWifiConfigMagic = 0x42573136UL; // "BW16"
const uint16_t kWifiConfigVersion = 1;
const unsigned long kReconnectIntervalMs = 10000;

struct WifiConfig {
    uint32_t magic;
    uint16_t version;
    uint16_t reserved;
    char ssid[33];
    char password[65];
    uint32_t crc32;
};

BW16BLETouch touch;
WifiConfig wifiCfg = {};
bool hasSavedWifi = false;
bool servicesRunning = false;
unsigned long lastReconnectAttemptMs = 0;

int tcpListener = -1;
int clientFd = -1;
int udpSock = -1;
bool mdnsRunning = false;
DNSServiceRef mdnsTouchRef = NULL;
char instanceName[24] = "bw16-touch";
char mdnsHost[24] = "Ameba";

char tcpLine[128];
size_t tcpLineUsed = 0;
bool tcpLineDiscard = false;

uint32_t calcCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320UL) : (crc >> 1);
        }
    }
    return ~crc;
}

bool loadWifiConfig(WifiConfig& out) {
    FlashMemory.read();
    WifiConfig tmp;
    memcpy(&tmp, FlashMemory.buf, sizeof(tmp));
    if (tmp.magic != kWifiConfigMagic || tmp.version != kWifiConfigVersion) return false;
    tmp.ssid[sizeof(tmp.ssid) - 1] = 0;
    tmp.password[sizeof(tmp.password) - 1] = 0;
    if (!tmp.ssid[0]) return false;
    const uint32_t expected = calcCrc32(reinterpret_cast<const uint8_t*>(&tmp),
                                        offsetof(WifiConfig, crc32));
    if (tmp.crc32 != expected) return false;
    out = tmp;
    return true;
}

bool saveWifiConfig(const char* ssid, const char* pass) {
    if (!ssid || !ssid[0] || strlen(ssid) >= sizeof(wifiCfg.ssid)) return false;
    if (pass && strlen(pass) >= sizeof(wifiCfg.password)) return false;
    WifiConfig tmp = {};
    tmp.magic = kWifiConfigMagic;
    tmp.version = kWifiConfigVersion;
    strncpy(tmp.ssid, ssid, sizeof(tmp.ssid) - 1);
    if (pass) strncpy(tmp.password, pass, sizeof(tmp.password) - 1);
    tmp.crc32 = calcCrc32(reinterpret_cast<const uint8_t*>(&tmp), offsetof(WifiConfig, crc32));
    memset(FlashMemory.buf, 0xFF, FlashMemory.buf_size);
    memcpy(FlashMemory.buf, &tmp, sizeof(tmp));
    FlashMemory.update();
    wifiCfg = tmp;
    hasSavedWifi = true;
    return true;
}

void clearWifiConfig() {
    memset(FlashMemory.buf, 0xFF, FlashMemory.buf_size);
    FlashMemory.update();
    memset(&wifiCfg, 0, sizeof(wifiCfg));
    hasSavedWifi = false;
}

void refreshInstanceName() {
    uint8_t mac[6] = {};
    WiFi.macAddress(mac);
    if (mac[0] || mac[1] || mac[2] || mac[3] || mac[4] || mac[5]) {
        snprintf(instanceName, sizeof(instanceName), "bw16-touch-%02x%02x", mac[4], mac[5]);
        snprintf(mdnsHost, sizeof(mdnsHost), "Ameba_%02X%02X%02X", mac[3], mac[4], mac[5]);
    }
}

void sendTcpLine(int fd, const char* text) {
    if (fd < 0) return;
    const size_t len = strlen(text);
    lwip_send(fd, text, len, 0);
}

void closeClient() {
    if (clientFd >= 0) {
        lwip_close(clientFd);
        clientFd = -1;
    }
    tcpLineUsed = 0;
    tcpLineDiscard = false;
}

void stopMdns() {
    if (mdnsTouchRef) {
        mDNSDeregisterService(mdnsTouchRef);
        mdnsTouchRef = NULL;
    }
    if (mdnsRunning) {
        mDNSResponderDeinit();
        mdnsRunning = false;
    }
}

void startMdns() {
    stopMdns();
    refreshInstanceName();
    if (mDNSResponderInit() != 0) return;
    mdnsRunning = true;

    TXTRecordRef txt;
    char txtBuf[128];
    memset(txtBuf, 0, sizeof(txtBuf));
    TXTRecordCreate(&txt, sizeof(txtBuf), txtBuf);
    TXTRecordSetValue(&txt, "ver", 5, "1.0.0");
    TXTRecordSetValue(&txt, "proto", 3, "tcp");

    char domain[] = "local";
    char touchType[] = "_bw16touch._tcp";
    mdnsTouchRef = mDNSRegisterService(instanceName, touchType, domain, kTcpPort, &txt);
    TXTRecordDeallocate(&txt);
}

void stopNetworkServices() {
    stopMdns();
    closeClient();
    if (tcpListener >= 0) {
        lwip_close(tcpListener);
        tcpListener = -1;
    }
    if (udpSock >= 0) {
        lwip_close(udpSock);
        udpSock = -1;
    }
    servicesRunning = false;
}

void rebootForWifiChange() {
    Serial.println("Rebooting to apply Wi-Fi configuration...");
    Serial.flush();
    stopNetworkServices();
    touch.end();
    delay(250);
    sys_reset();
}

bool startNetworkServices() {
    stopNetworkServices();

    tcpListener = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (tcpListener < 0) return false;
    int one = 1;
    lwip_setsockopt(tcpListener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kTcpPort);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (lwip_bind(tcpListener, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 ||
        lwip_listen(tcpListener, 2) < 0) {
        stopNetworkServices();
        return false;
    }

    udpSock = lwip_socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (udpSock >= 0) {
        lwip_setsockopt(udpSock, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        struct sockaddr_in uaddr;
        memset(&uaddr, 0, sizeof(uaddr));
        uaddr.sin_family = AF_INET;
        uaddr.sin_port = htons(kDiscoveryPort);
        uaddr.sin_addr.s_addr = INADDR_ANY;
        if (lwip_bind(udpSock, reinterpret_cast<struct sockaddr*>(&uaddr), sizeof(uaddr)) < 0) {
            lwip_close(udpSock);
            udpSock = -1;
        }
    }

    startMdns();
    servicesRunning = true;
    return true;
}

void connectStationNow() {
    stopNetworkServices();
    if (!hasSavedWifi) return;
    lastReconnectAttemptMs = millis();
    Serial.print("Connecting to Wi-Fi SSID: ");
    Serial.println(wifiCfg.ssid);
    int status = wifiCfg.password[0]
                     ? WiFi.begin(wifiCfg.ssid, wifiCfg.password)
                     : WiFi.begin(wifiCfg.ssid);
    if (status == WL_CONNECTED) {
        WiFi.disablePowerSave();
        if (startNetworkServices()) {
            Serial.print("TCP control ready: ");
            Serial.print(WiFi.localIP());
            Serial.print(":");
            Serial.print(kTcpPort);
            Serial.print(" (mDNS: ");
            Serial.print(mdnsHost);
            Serial.print(".local, service: ");
            Serial.print(instanceName);
            Serial.println(")");
        }
    } else {
        Serial.println("Wi-Fi connect failed; retrying in 10 s");
    }
}

bool parseEasing(const char* name, BW16BLETouch::Easing& out) {
    if (!name || !strcmp(name, "linear")) { out = BW16BLETouch::Easing::Linear; return true; }
    if (!strcmp(name, "easeinout")) { out = BW16BLETouch::Easing::EaseInOut; return true; }
    if (!strcmp(name, "easein")) { out = BW16BLETouch::Easing::EaseIn; return true; }
    if (!strcmp(name, "easeout")) { out = BW16BLETouch::Easing::EaseOut; return true; }
    return false;
}

void executeTcpCommand(char* line) {
    char* cmd = strtok(line, " \t");
    if (!cmd) return;

    uint16_t args[7];
    unsigned count = 0;
    const char* trailing = NULL;
    const bool acceptsEasing6 = !strcmp(cmd, "swipe") || !strcmp(cmd, "pinch") || !strcmp(cmd, "pinchpx");
    const bool acceptsEasing7 = !strcmp(cmd, "drag") || !strcmp(cmd, "twoswipe") || !strcmp(cmd, "twoswipepx");
    for (char* tok = strtok(NULL, " \t"); tok; tok = strtok(NULL, " \t")) {
        if (((acceptsEasing6 && count == 6) || (acceptsEasing7 && count == 7)) && !trailing) {
            trailing = tok;
            continue;
        }
        char* end;
        unsigned long val = strtoul(tok, &end, 10);
        if (*tok < '0' || *tok > '9' || *end || val > 65535 || count == 7 || trailing) {
            sendTcpLine(clientFd, "ERR invalid argument\n");
            return;
        }
        args[count++] = uint16_t(val);
    }

    if (!strcmp(cmd, "ping") && !count) {
        sendTcpLine(clientFd, "PONG\n");
        return;
    }
    if (!strcmp(cmd, "status") && !count) {
        sendTcpLine(clientFd, touch.isConnected() ? "connected\n" : "disconnected\n");
        return;
    }
    if (!strcmp(cmd, "info") && !count) {
        char buf[128];
        snprintf(buf, sizeof(buf),
                 "connected=%d auth=%d ready=%d busy=%d interval_ms=%.2f bonds=%u\n",
                 touch.isConnected() ? 1 : 0, touch.isAuthenticated() ? 1 : 0,
                 touch.isReady() ? 1 : 0, touch.isBusy() ? 1 : 0,
                 double(touch.connIntervalMs()), unsigned(touch.bondCount()));
        sendTcpLine(clientFd, buf);
        return;
    }

    bool ok = false;
    if (!strcmp(cmd, "cancel") && !count) {
        ok = touch.cancel();
    } else if (!strcmp(cmd, "clearbonds") && !count) {
        ok = touch.clearBonds();
    } else if (!strcmp(cmd, "interval") && count == 2) {
        ok = touch.requestConnInterval(float(args[0]), float(args[1]));
    } else if (!strcmp(cmd, "size") && count == 2) {
        ok = touch.setScreenResolution(args[0], args[1]);
    } else if (!strcmp(cmd, "rotation") && count == 1) {
        ok = touch.setRotation(args[0]);
    } else if (!strcmp(cmd, "press") && count == 2) {
        ok = touch.press(args[0], args[1]);
    } else if (!strcmp(cmd, "move") && count == 2) {
        ok = touch.moveTo(args[0], args[1]);
    } else if (!strcmp(cmd, "release") && !count) {
        ok = touch.release();
    } else if (!strcmp(cmd, "releaseall") && !count) {
        ok = touch.releaseAll();
    } else if (!strcmp(cmd, "pixel") && (count == 2 || count == 3)) {
        ok = touch.startTapPixel(args[0], args[1], count == 3 ? args[2] : 60);
    } else if (!strcmp(cmd, "tap") && (count == 2 || count == 3)) {
        ok = touch.startTap(args[0], args[1], count == 3 ? args[2] : 60);
    } else if (!strcmp(cmd, "doubletap") && (count == 2 || count == 3)) {
        ok = touch.startDoubleTap(args[0], args[1], count == 3 ? args[2] : 120);
    } else if (!strcmp(cmd, "longpress") && count == 3) {
        ok = touch.startLongPress(args[0], args[1], args[2]);
    } else if (!strcmp(cmd, "swipe") && count == 6) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            sendTcpLine(clientFd, "ERR invalid easing\n");
            return;
        }
        ok = touch.startSwipe(args[0], args[1], args[2], args[3], args[4], args[5],
                              BW16BLETouch::Units::Hid, easing);
    } else if (!strcmp(cmd, "drag") && count == 7) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            sendTcpLine(clientFd, "ERR invalid easing\n");
            return;
        }
        ok = touch.startLongPressDrag(args[0], args[1], args[2], args[3], args[4], args[5],
                                      args[6], BW16BLETouch::Units::Hid, easing);
    } else if ((!strcmp(cmd, "pinch") || !strcmp(cmd, "pinchpx")) && count == 6) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            sendTcpLine(clientFd, "ERR invalid easing\n");
            return;
        }
        const BW16BLETouch::Units units = !strcmp(cmd, "pinchpx")
                                              ? BW16BLETouch::Units::Pixels
                                              : BW16BLETouch::Units::Hid;
        ok = touch.startPinch(args[0], args[1], args[2], args[3], args[4], args[5], units, easing);
    } else if ((!strcmp(cmd, "twoswipe") || !strcmp(cmd, "twoswipepx")) && count == 7) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            sendTcpLine(clientFd, "ERR invalid easing\n");
            return;
        }
        const BW16BLETouch::Units units = !strcmp(cmd, "twoswipepx")
                                              ? BW16BLETouch::Units::Pixels
                                              : BW16BLETouch::Units::Hid;
        ok = touch.startTwoFingerSwipe(args[0], args[1], args[2], args[3], args[4],
                                       args[5], args[6], units, easing);
    } else {
        sendTcpLine(clientFd,
                    "ERR commands: ping|status|info|cancel|clearbonds|interval|size|rotation|"
                    "press|move|release|releaseall|tap|pixel|doubletap|longpress|swipe|drag|"
                    "pinch|pinchpx|twoswipe|twoswipepx\n");
        return;
    }
    sendTcpLine(clientFd, ok ? "OK\n" : "ERR check connection, bounds or state\n");
}

void handleTcpReadable() {
    uint8_t chunk[128];
    int n = lwip_recv(clientFd, chunk, sizeof(chunk), 0);
    if (n <= 0) {
        closeClient();
        return;
    }
    for (int i = 0; i < n && clientFd >= 0; ++i) {
        const char c = char(chunk[i]);
        if (c == '\r' || c == '\n') {
            tcpLine[tcpLineUsed] = 0;
            if (tcpLineDiscard) {
                sendTcpLine(clientFd, "ERR line too long\n");
            } else if (tcpLineUsed > 0) {
                executeTcpCommand(tcpLine);
            }
            tcpLineUsed = 0;
            tcpLineDiscard = false;
        } else if (c <= 0 || tcpLineUsed + 1 >= sizeof(tcpLine)) {
            tcpLineDiscard = true;
        } else {
            tcpLine[tcpLineUsed++] = c;
        }
    }
}

void handleUdpDiscovery() {
    uint8_t pkt[64];
    struct sockaddr_in from;
    socklen_t fromLen = sizeof(from);
    int n = lwip_recvfrom(udpSock, pkt, sizeof(pkt) - 1, 0,
                          reinterpret_cast<struct sockaddr*>(&from), &fromLen);
    if (n <= 0) return;
    pkt[n] = 0;
    if (strncmp(reinterpret_cast<const char*>(pkt), "BW16TOUCH_DISCOVER", 18) != 0) return;

    IPAddress ip = WiFi.localIP();
    char reply[192];
    int len = snprintf(reply, sizeof(reply),
                       "BW16TOUCH v=1.0.0 proto=tcp port=%u service=%s host=%s.local ip=%u.%u.%u.%u "
                       "ble_ready=%d interval_ms=%.2f busy=%d\n",
                       unsigned(kTcpPort), instanceName, mdnsHost,
                       unsigned(ip[0]), unsigned(ip[1]), unsigned(ip[2]), unsigned(ip[3]),
                       touch.isReady() ? 1 : 0, double(touch.connIntervalMs()),
                       touch.isBusy() ? 1 : 0);
    if (len > 0 && size_t(len) < sizeof(reply)) {
        lwip_sendto(udpSock, reply, size_t(len), 0,
                    reinterpret_cast<struct sockaddr*>(&from), sizeof(from));
    }
}

void handleSerialCommand(char* line) {
    while (*line == ' ' || *line == '\t') ++line;
    if (!*line) return;
    if (!strcmp(line, "wifi status")) {
        Serial.print("connected=");
        Serial.print(WiFi.status() == WL_CONNECTED ? 1 : 0);
        Serial.print(" ssid=");
        Serial.print(hasSavedWifi ? wifiCfg.ssid : "(none)");
        Serial.print(" ip=");
        Serial.print(WiFi.localIP());
        Serial.print(" port=");
        Serial.print(kTcpPort);
        Serial.print(" ble_ready=");
        Serial.print(touch.isReady() ? 1 : 0);
        Serial.print(" interval_ms=");
        Serial.print(touch.connIntervalMs(), 2);
        Serial.print(" bonds=");
        Serial.println(touch.bondCount());
        return;
    }
    if (!strcmp(line, "wifi clear")) {
        clearWifiConfig();
        Serial.println("Cleared saved Wi-Fi credentials");
        rebootForWifiChange();
        return;
    }
    if (!strncmp(line, "wifi ", 5)) {
        char* p = line + 5;
        while (*p == ' ' || *p == '\t') ++p;
        char* ssid = p;
        while (*p && *p != ' ' && *p != '\t') ++p;
        char* pass = p;
        if (*p) {
            *p++ = 0;
            while (*p == ' ' || *p == '\t') ++p;
            pass = p;
        }
        if (!saveWifiConfig(ssid, pass)) {
            Serial.println("ERR invalid SSID or password length");
            return;
        }
        Serial.println("OK saved Wi-Fi credentials");
        rebootForWifiChange();
        return;
    }
    if (!strcmp(line, "clearbonds")) {
        Serial.println(touch.clearBonds() ? "OK bonds cleared" : "ERR clearbonds");
        return;
    }
    Serial.println("Commands: wifi <ssid> [password] | wifi status | wifi clear | clearbonds");
}

void pollSerial() {
    static char line[128];
    static size_t used = 0;
    static bool discard = false;
    while (Serial.available()) {
        int c = Serial.read();
        if (c == '\r' || c == '\n') {
            line[used] = 0;
            if (!discard) handleSerialCommand(line);
            else Serial.println("ERR line too long");
            used = 0;
            discard = false;
        } else if (c <= 0 || used + 1 >= sizeof(line)) {
            discard = true;
        } else {
            line[used++] = char(c);
        }
    }
}

void maintainWifi() {
    if (WiFi.status() == WL_CONNECTED) {
        if (!servicesRunning) {
            WiFi.disablePowerSave();
            if (startNetworkServices()) {
                Serial.print("Wi-Fi restored: ");
                Serial.print(WiFi.localIP());
                Serial.print(":");
                Serial.println(kTcpPort);
            }
        }
        return;
    }
    if (servicesRunning) {
        Serial.println("Wi-Fi disconnected; stopping TCP server");
        stopNetworkServices();
    }
    if (hasSavedWifi && millis() - lastReconnectAttemptMs >= kReconnectIntervalMs) {
        connectStationNow();
    }
}
} // namespace

void setup() {
    Serial.begin(115200);
    hasSavedWifi = loadWifiConfig(wifiCfg);
    Serial.println("Commands: wifi <ssid> [password] | wifi status | wifi clear | clearbonds");
    // Initialize WLAN before BLE so AmebaD RF/coexistence hardware is configured cleanly.
    if (hasSavedWifi) {
        connectStationNow();
    } else {
        Serial.println("No saved Wi-Fi. Send over Serial: wifi <ssid> [password]");
    }
    touch.begin();
}

void loop() {
    touch.update();
    pollSerial();
    maintainWifi();

    if (servicesRunning) {
        fd_set rfds;
        FD_ZERO(&rfds);
        int maxFd = -1;
        if (tcpListener >= 0) {
            FD_SET(tcpListener, &rfds);
            if (tcpListener > maxFd) maxFd = tcpListener;
        }
        if (clientFd >= 0) {
            FD_SET(clientFd, &rfds);
            if (clientFd > maxFd) maxFd = clientFd;
        }
        if (udpSock >= 0) {
            FD_SET(udpSock, &rfds);
            if (udpSock > maxFd) maxFd = udpSock;
        }
        if (maxFd >= 0) {
            struct timeval tv;
            tv.tv_sec = 0;
            tv.tv_usec = touch.isBusy() ? 0 : 1000;
            int ready = lwip_select(maxFd + 1, &rfds, NULL, NULL, &tv);
            if (ready > 0) {
                if (tcpListener >= 0 && FD_ISSET(tcpListener, &rfds)) {
                    struct sockaddr_in cliAddr;
                    socklen_t cliLen = sizeof(cliAddr);
                    int incoming = lwip_accept(
                        tcpListener, reinterpret_cast<struct sockaddr*>(&cliAddr), &cliLen);
                    if (incoming >= 0) {
                        closeClient();
                        clientFd = incoming;
                        int one = 1;
                        lwip_setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                        lwip_setsockopt(clientFd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof(one));
                        sendTcpLine(clientFd, "BW16BLETouch TCP ready\n");
                    }
                }
                if (clientFd >= 0 && FD_ISSET(clientFd, &rfds)) {
                    handleTcpReadable();
                }
                if (udpSock >= 0 && FD_ISSET(udpSock, &rfds)) {
                    handleUdpDiscovery();
                }
            }
        }
    } else {
        delay(touch.isBusy() ? 1 : 5);
    }
}
