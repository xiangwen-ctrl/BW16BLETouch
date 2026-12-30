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
#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
const uint16_t kHttpPort = 80;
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
bool apMode = false;
bool servicesRunning = false;
unsigned long lastReconnectAttemptMs = 0;

int httpListener = -1;
int udpSock = -1;
bool mdnsRunning = false;
DNSServiceRef mdnsHttpRef = NULL;
DNSServiceRef mdnsTouchRef = NULL;
char instanceName[24] = "bw16-touch";
char mdnsHost[24] = "Ameba";
char apSsid[24] = "BW16-Touch-Setup";

const char controlPage[] =
    "<!doctype html>\n"
    "<html lang=\"en\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
    "<title>BW16 Touch</title>\n"
    "<style>\n"
    "*{box-sizing:border-box}body{font:16px system-ui,sans-serif;color:#192f36;background:#f5f7f6;margin:0}\n"
    "main{max-width:34rem;margin:4vh auto;padding:1.5rem}h1{margin:0 0 .8rem}\n"
    ".bar{font-size:.9rem;margin-bottom:1rem;padding:.6rem .8rem;background:#e8f0ef;border-radius:6px}\n"
    "form{padding:1.3rem;background:white;border:1px solid #cbd4d4;border-radius:8px}\n"
    ".row{display:grid;grid-template-columns:1fr 1fr;gap:1rem;margin-bottom:1rem}\n"
    "label{display:grid;gap:.35rem}input,select,button{font:inherit;padding:.55rem;border:1px solid #aebdbc;border-radius:4px;width:100%}\n"
    "button{background:#105b57;color:white;border:0;cursor:pointer}button.alt{background:#8b3a3a}\n"
    "button:disabled{opacity:.6}output{display:block;margin-top:.7rem}[hidden]{display:none}\n"
    "</style><main><h1>BW16 Touch</h1><div id=\"st\" class=\"bar\">Loading status...</div><form id=\"control\">\n"
    "<div class=\"row\"><label>Gesture<select id=\"gesture\"><option value=\"tap\">Tap</option><option value=\"longpress\">Long press</option><option value=\"swipe\">Swipe</option></select></label>\n"
    "<label>Coordinates<select id=\"units\"><option value=\"hid\">HID (0-32767)</option><option value=\"px\">Screen pixels</option></select></label></div>\n"
    "<div class=\"row\" id=\"size\"><label>Screen width<input id=\"w\" type=\"number\" min=\"1\" max=\"32768\" required placeholder=\"1080\"></label>\n"
    "<label>Screen height<input id=\"h\" type=\"number\" min=\"1\" max=\"32768\" required placeholder=\"2400\"></label></div>\n"
    "<div class=\"row\"><label>X<input id=\"x\" type=\"number\" min=\"0\" max=\"32767\" required value=\"16384\"></label>\n"
    "<label>Y<input id=\"y\" type=\"number\" min=\"0\" max=\"32767\" required value=\"16384\"></label></div>\n"
    "<div class=\"row\" id=\"end\"><label>End X<input id=\"ex\" type=\"number\" min=\"0\" max=\"32767\" required></label>\n"
    "<label>End Y<input id=\"ey\" type=\"number\" min=\"0\" max=\"32767\" required></label></div>\n"
    "<div class=\"row\" id=\"timing\"><label>Duration (ms)<input id=\"ms\" type=\"number\" min=\"1\" max=\"65535\" required value=\"800\"></label>\n"
    "<label id=\"stepsLabel\">Steps<input id=\"steps\" type=\"number\" min=\"1\" required value=\"30\"></label></div>\n"
    "<div class=\"row\" id=\"easeRow\"><label>Easing<select id=\"easing\"><option value=\"linear\">Linear</option><option value=\"easeinout\">EaseInOut</option><option value=\"easein\">EaseIn</option><option value=\"easeout\">EaseOut</option></select></label><div></div></div>\n"
    "<div class=\"row\"><button type=\"submit\">Tap</button><button type=\"button\" id=\"cancelBtn\" class=\"alt\">Cancel</button></div>\n"
    "<output aria-live=\"polite\"></output></form></main>\n"
    "<script>\n"
    "const $=id=>document.getElementById(id),form=$('control'),btn=form.querySelector('button[type=submit]'),out=form.querySelector('output');\n"
    "function visible(id,on){const g=$(id);g.hidden=!on;g.querySelectorAll('input,select').forEach(i=>i.disabled=!on)}\n"
    "function upd(){\n"
    " const g=$('gesture').value,px=$('units').value==='px';\n"
    " visible('size',px);visible('end',g==='swipe');visible('timing',g!=='tap');visible('stepsLabel',g==='swipe');visible('easeRow',g==='swipe');\n"
    " for(const id of ['x','ex']) $(id).max=px&&$('w').value?Number($('w').value)-1:32767;\n"
    " for(const id of ['y','ey']) $(id).max=px&&$('h').value?Number($('h').value)-1:32767;\n"
    " $('steps').max=$('ms').value||65535;btn.textContent=$('gesture').selectedOptions[0].text;\n"
    "}\n"
    "$('units').onchange=()=>{for(const id of ['x','y','ex','ey']) $(id).value='';upd()};\n"
    "form.oninput=upd;upd();\n"
    "async function poll(){try{const s=await(await fetch('/status')).json();\n"
    " $('st').textContent=`BLE: ${s.ble_ready?'Ready':(s.ble_connected?'Connected':'Disconnected')} | Interval: ${s.interval_ms.toFixed(2)} ms | Busy: ${s.busy?'Yes':'No'} | Bonds: ${s.bonds}`;\n"
    "}catch(e){}}\n"
    "poll();setInterval(poll,1500);\n"
    "$('cancelBtn').onclick=async()=>{try{const r=await fetch('/cancel',{method:'POST'});out.textContent=r.status+' '+await r.text();poll()}catch(e){out.textContent=e.message}};\n"
    "form.onsubmit=async e=>{e.preventDefault();if(btn.disabled)return;\n"
    " const g=$('gesture').value,parts=$('units').value==='px'?['px',$('w').value,$('h').value]:[];\n"
    " parts.push(g,$('x').value,$('y').value);\n"
    " if(g==='swipe')parts.push($('ex').value,$('ey').value);\n"
    " if(g!=='tap')parts.push($('ms').value);\n"
    " if(g==='swipe'){parts.push($('steps').value);if($('easing').value!=='linear')parts.push($('easing').value);}\n"
    " btn.disabled=true;out.textContent='Sending...';\n"
    " try{const r=await fetch('/'+parts.join('/'),{method:'POST'});out.textContent=r.status+' '+await r.text();poll()}\n"
    " catch(err){out.textContent=err.message}finally{btn.disabled=false}};\n"
    "</script></html>\n";

const char setupPage[] =
    "<!doctype html>\n"
    "<html lang=\"en\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">\n"
    "<title>BW16 Touch Wi-Fi Setup</title>\n"
    "<style>\n"
    "*{box-sizing:border-box}body{font:16px system-ui,sans-serif;color:#192f36;background:#f5f7f6;margin:0}\n"
    "main{max-width:28rem;margin:8vh auto;padding:1.5rem}form{padding:1.3rem;background:white;border:1px solid #cbd4d4;border-radius:8px;display:grid;gap:1rem}\n"
    "label{display:grid;gap:.35rem}input,button{font:inherit;padding:.55rem;border:1px solid #aebdbc;border-radius:4px;width:100%}\n"
    "button{background:#105b57;color:white;border:0;cursor:pointer}\n"
    "</style><main><h1>BW16 Touch Wi-Fi Setup</h1><form method=\"POST\" action=\"/wifi\">\n"
    "<label>Wi-Fi SSID<input name=\"ssid\" maxlength=\"32\" required></label>\n"
    "<label>Password (leave empty for open network)<input name=\"pass\" type=\"password\" maxlength=\"64\"></label>\n"
    "<button type=\"submit\">Save and Connect</button></form></main></html>\n";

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

bool sendAll(int fd, const void* data, size_t len) {
    const uint8_t* ptr = static_cast<const uint8_t*>(data);
    size_t sent = 0;
    while (sent < len) {
        int n = lwip_send(fd, ptr + sent, len - sent, 0);
        if (n <= 0) return false;
        sent += size_t(n);
    }
    return true;
}

void respond(int client, const char* status, const char* type, const char* body) {
    char header[208];
    const size_t bodyLen = strlen(body);
    int n = snprintf(header, sizeof(header),
                     "HTTP/1.1 %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n"
                     "Connection: close\r\nCache-Control: no-store\r\n\r\n",
                     status, type, unsigned(bodyLen));
    if (n > 0 && size_t(n) < sizeof(header) && sendAll(client, header, size_t(n))) {
        sendAll(client, body, bodyLen);
    }
}

void stopMdns() {
    if (mdnsHttpRef) {
        mDNSDeregisterService(mdnsHttpRef);
        mdnsHttpRef = NULL;
    }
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
    TXTRecordSetValue(&txt, "proto", 4, "http");

    char domain[] = "local";
    char httpType[] = "_http._tcp";
    char touchType[] = "_bw16touch._tcp";
    mdnsHttpRef = mDNSRegisterService(instanceName, httpType, domain, kHttpPort, &txt);
    mdnsTouchRef = mDNSRegisterService(instanceName, touchType, domain, kHttpPort, &txt);
    TXTRecordDeallocate(&txt);
}

void stopNetworkServices() {
    stopMdns();
    if (httpListener >= 0) {
        lwip_close(httpListener);
        httpListener = -1;
    }
    if (udpSock >= 0) {
        lwip_close(udpSock);
        udpSock = -1;
    }
    servicesRunning = false;
}

bool startNetworkServices(bool enableMdns) {
    stopNetworkServices();

    httpListener = lwip_socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (httpListener < 0) return false;
    int one = 1;
    lwip_setsockopt(httpListener, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(kHttpPort);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (lwip_bind(httpListener, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0 ||
        lwip_listen(httpListener, 3) < 0) {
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

    if (enableMdns) startMdns();
    servicesRunning = true;
    return true;
}

void startSoftApSetup() {
    stopNetworkServices();
    apMode = true;
    char channel[] = "6";
    if (WiFi.apbegin(apSsid, channel) == WL_CONNECTED) {
        refreshInstanceName();
        startNetworkServices(false);
        Serial.print("Setup SoftAP started: ");
        Serial.print(apSsid);
        Serial.print(" -> open http://");
        Serial.println(WiFi.localIP());
    } else {
        Serial.println("Failed to start SoftAP; use serial: wifi <ssid> [password]");
    }
}

void rebootForWifiChange() {
    Serial.println("Rebooting to apply Wi-Fi configuration...");
    Serial.flush();
    stopNetworkServices();
    touch.end();
    delay(250);
    sys_reset();
}

void connectStationNow() {
    if (!hasSavedWifi) {
        startSoftApSetup();
        return;
    }
    stopNetworkServices();
    apMode = false;
    lastReconnectAttemptMs = millis();
    Serial.print("Connecting to Wi-Fi SSID: ");
    Serial.println(wifiCfg.ssid);
    int status = wifiCfg.password[0]
                     ? WiFi.begin(wifiCfg.ssid, wifiCfg.password)
                     : WiFi.begin(wifiCfg.ssid);
    if (status == WL_CONNECTED) {
        WiFi.disablePowerSave();
        if (startNetworkServices(true)) {
            Serial.print("HTTP ready: http://");
            Serial.print(WiFi.localIP());
            Serial.print(" (mDNS: http://");
            Serial.print(mdnsHost);
            Serial.print(".local, service: ");
            Serial.print(instanceName);
            Serial.println(")");
        }
    } else {
        Serial.println("Wi-Fi connect failed; will retry in 10 s (or send: wifi <ssid> [pass])");
    }
}

int hexVal(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void urlDecode(const char* src, size_t srcLen, char* dst, size_t dstCap) {
    size_t out = 0;
    for (size_t i = 0; i < srcLen && out + 1 < dstCap; ++i) {
        if (src[i] == '+') {
            dst[out++] = ' ';
        } else if (src[i] == '%' && i + 2 < srcLen) {
            int hi = hexVal(src[i + 1]);
            int lo = hexVal(src[i + 2]);
            if (hi >= 0 && lo >= 0) {
                dst[out++] = char((hi << 4) | lo);
                i += 2;
            }
        } else {
            dst[out++] = src[i];
        }
    }
    dst[out] = 0;
}

bool takeNumber(const char*& path, uint16_t& value) {
    if (*path != '/') return false;
    ++path;
    if (*path < '0' || *path > '9') return false;
    uint32_t number = 0;
    do {
        number = number * 10 + (*path++ - '0');
        if (number > 65535) return false;
    } while (*path >= '0' && *path <= '9');
    value = uint16_t(number);
    return *path == '/' || *path == 0;
}

bool parseEasingName(const char* name, BW16BLETouch::Easing& out) {
    if (!name || !strcmp(name, "linear")) { out = BW16BLETouch::Easing::Linear; return true; }
    if (!strcmp(name, "easeinout")) { out = BW16BLETouch::Easing::EaseInOut; return true; }
    if (!strcmp(name, "easein")) { out = BW16BLETouch::Easing::EaseIn; return true; }
    if (!strcmp(name, "easeout")) { out = BW16BLETouch::Easing::EaseOut; return true; }
    return false;
}

void handleStatus(int client) {
    char body[192];
    snprintf(body, sizeof(body),
             "{\"ble_connected\":%d,\"ble_auth\":%d,\"ble_ready\":%d,"
             "\"interval_ms\":%.2f,\"busy\":%d,\"bonds\":%u,\"wifi_mode\":\"%s\"}",
             touch.isConnected() ? 1 : 0,
             touch.isAuthenticated() ? 1 : 0,
             touch.isReady() ? 1 : 0,
             double(touch.connIntervalMs()),
             touch.isBusy() ? 1 : 0,
             unsigned(touch.bondCount()),
             apMode ? "ap" : "sta");
    respond(client, "200 OK", "application/json", body);
}

void handleWifiForm(int client, const char* body) {
    char ssid[33] = {};
    char pass[65] = {};
    const char* p = body;
    while (*p) {
        const char* amp = strchr(p, '&');
        const size_t partLen = amp ? size_t(amp - p) : strlen(p);
        const char* eq = static_cast<const char*>(memchr(p, '=', partLen));
        if (eq) {
            const size_t keyLen = size_t(eq - p);
            const char* val = eq + 1;
            const size_t valLen = partLen - keyLen - 1;
            if (keyLen == 4 && !strncmp(p, "ssid", 4)) urlDecode(val, valLen, ssid, sizeof(ssid));
            else if (keyLen == 4 && !strncmp(p, "pass", 4)) urlDecode(val, valLen, pass, sizeof(pass));
        }
        if (!amp) break;
        p = amp + 1;
    }
    if (!saveWifiConfig(ssid, pass)) {
        respond(client, "400 Bad Request", "text/plain", "Invalid SSID or password");
        return;
    }
    respond(client, "200 OK", "text/plain", "Saved Wi-Fi settings. Rebooting into station mode...");
    delay(250);
    rebootForWifiChange();
}

void gestureRequest(int client, char* pathAndQuery) {
    bool syncWait = false;
    char* query = strchr(pathAndQuery, '?');
    if (query) {
        *query++ = 0;
        if (!strcmp(query, "sync=1")) syncWait = true;
    }

    const char* path = pathAndQuery;
    if (!strcmp(path, "/cancel")) {
        const bool cancelled = touch.cancel();
        respond(client, "200 OK", "text/plain", cancelled ? "Gesture cancelled" : "Idle");
        return;
    }

    BW16BLETouch::Units units = BW16BLETouch::Units::Hid;
    uint16_t width = 32768, height = 32768;
    if (!strncmp(path, "/px/", 4)) {
        units = BW16BLETouch::Units::Pixels;
        path += 3;
        if (!takeNumber(path, width) || !takeNumber(path, height) ||
            !width || !height || width > 32768 || height > 32768) {
            respond(client, "400 Bad Request", "text/plain", "Invalid screen dimensions");
            return;
        }
    }
    enum GestureKind { kTap, kLongPress, kSwipe, kPinch, kTwoSwipe } kind = kTap;
    unsigned count = 0;
    if (!strncmp(path, "/tap/", 5)) { kind = kTap; count = 2; path += 4; }
    else if (!strncmp(path, "/longpress/", 11)) { kind = kLongPress; count = 3; path += 10; }
    else if (!strncmp(path, "/swipe/", 7)) { kind = kSwipe; count = 6; path += 6; }
    else if (!strncmp(path, "/pinch/", 7)) { kind = kPinch; count = 6; path += 6; }
    else if (!strncmp(path, "/twoswipe/", 10)) { kind = kTwoSwipe; count = 7; path += 9; }
    else {
        respond(client, "404 Not Found", "text/plain", "Unknown gesture");
        return;
    }

    uint16_t a[7] = {};
    for (unsigned i = 0; i < count; ++i) {
        if (!takeNumber(path, a[i])) {
            respond(client, "400 Bad Request", "text/plain", "Expected decimal arguments");
            return;
        }
    }

    BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
    const bool hasEasing = (kind == kSwipe || kind == kPinch || kind == kTwoSwipe);
    if (hasEasing && *path == '/') {
        if (!parseEasingName(path + 1, easing)) {
            respond(client, "400 Bad Request", "text/plain", "Invalid easing name");
            return;
        }
        path += strlen(path);
    }

    bool valid = !*path;
    if (kind == kTap) {
        valid = valid && a[0] < width && a[1] < height;
    } else if (kind == kLongPress) {
        valid = valid && a[0] < width && a[1] < height && a[2] > 0;
    } else if (kind == kSwipe) {
        valid = valid && a[0] < width && a[1] < height && a[2] < width && a[3] < height &&
                a[5] > 0 && a[5] <= a[4];
    } else if (kind == kPinch) {
        const uint32_t s1h0 = a[2] / 2U, s1h1 = a[2] - s1h0;
        const uint32_t s2h0 = a[3] / 2U, s2h1 = a[3] - s2h0;
        valid = valid && a[2] > 0 && a[3] > 0 && a[5] > 0 && a[5] <= a[4] &&
                a[1] < height && a[0] >= s1h0 && uint32_t(a[0]) + s1h1 < width &&
                a[0] >= s2h0 && uint32_t(a[0]) + s2h1 < width;
    } else {
        valid = valid && a[0] < width && a[1] < height && a[2] < width && a[3] < height &&
                a[4] > 0 && a[6] > 0 && a[6] <= a[5];
    }
    if (!valid) {
        respond(client, "400 Bad Request", "text/plain", "Invalid coordinates, duration or steps");
        return;
    }

    if (touch.isBusy()) {
        respond(client, "409 Conflict", "text/plain", "Touch busy");
        return;
    }

    bool ok = units == BW16BLETouch::Units::Hid || touch.setScreenResolution(width, height);
    const char* result = "Tap submitted";
    if (kind == kTap) {
        ok = ok && touch.startTap(a[0], a[1], 60, units);
    } else if (kind == kLongPress) {
        ok = ok && touch.startLongPress(a[0], a[1], a[2], units);
        result = "Long press submitted";
    } else if (kind == kSwipe) {
        ok = ok && touch.startSwipe(a[0], a[1], a[2], a[3], a[4], a[5], units, easing);
        result = "Swipe submitted";
    } else if (kind == kPinch) {
        ok = ok && touch.startPinch(a[0], a[1], a[2], a[3], a[4], a[5], units, easing);
        result = "Pinch submitted";
    } else {
        ok = ok && touch.startTwoFingerSwipe(a[0], a[1], a[2], a[3], a[4], a[5], a[6],
                                             units, easing);
        result = "Two-finger swipe submitted";
    }
    if (ok && syncWait) {
        while (touch.update()) delay(1);
    }
    respond(client, ok ? "200 OK" : "409 Conflict", "text/plain", ok ? result : "Touch unavailable");
}

void serveHttpClient(int client) {
    int timeoutMs = 500;
    int one = 1;
    lwip_setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeoutMs, sizeof(timeoutMs));
    lwip_setsockopt(client, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    char buf[1024];
    size_t used = 0;
    const unsigned long start = millis();
    char* headerEnd = NULL;
    while (used + 1 < sizeof(buf) && millis() - start < 2000) {
        int n = lwip_recv(client, buf + used, sizeof(buf) - 1 - used, 0);
        if (n <= 0) break;
        used += size_t(n);
        buf[used] = 0;
        headerEnd = strstr(buf, "\r\n\r\n");
        if (headerEnd) break;
    }
    if (!headerEnd) {
        respond(client, "400 Bad Request", "text/plain", "Incomplete or oversized request");
        return;
    }

    // Parse Content-Length if needed (for /wifi POST in SoftAP mode).
    size_t contentLen = 0;
    const char clKey[] = "content-length:";
    for (char* p = buf; p + 15 <= headerEnd; ++p) {
        if (p == buf || p[-1] == '\n') {
            bool match = true;
            for (size_t i = 0; i < 15; ++i) {
                if (tolower(static_cast<unsigned char>(p[i])) != clKey[i]) {
                    match = false;
                    break;
                }
            }
            if (match) {
                contentLen = size_t(strtoul(p + 15, NULL, 10));
                break;
            }
        }
    }
    char* body = headerEnd + 4;
    size_t haveBody = used - size_t(body - buf);
    while (haveBody < contentLen && used + 1 < sizeof(buf) && millis() - start < 2000) {
        int n = lwip_recv(client, buf + used, sizeof(buf) - 1 - used, 0);
        if (n <= 0) break;
        used += size_t(n);
        buf[used] = 0;
        haveBody = used - size_t(body - buf);
    }

    char* lineEnd = strstr(buf, "\r\n");
    if (!lineEnd) {
        respond(client, "400 Bad Request", "text/plain", "Invalid request line");
        return;
    }
    *lineEnd = 0;
    const size_t lineLen = size_t(lineEnd - buf);
    if (lineLen < 11) {
        respond(client, "400 Bad Request", "text/plain", "Invalid request line");
        return;
    }
    char* version = buf + lineLen - 9;
    if (strcmp(version, " HTTP/1.1") && strcmp(version, " HTTP/1.0")) {
        respond(client, "400 Bad Request", "text/plain", "Unsupported HTTP version");
        return;
    }
    *version = 0;

    if (!strcmp(buf, "GET /")) {
        respond(client, "200 OK", "text/html; charset=utf-8", apMode ? setupPage : controlPage);
    } else if (!strcmp(buf, "GET /status")) {
        handleStatus(client);
    } else if (apMode && !strcmp(buf, "POST /wifi")) {
        handleWifiForm(client, body);
    } else if (!apMode && !strncmp(buf, "POST ", 5)) {
        gestureRequest(client, buf + 5);
    } else {
        respond(client, "404 Not Found", "text/plain", "Not found");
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
                       "BW16TOUCH v=1.0.0 proto=http port=%u service=%s host=%s.local ip=%u.%u.%u.%u "
                       "ble_ready=%d interval_ms=%.2f busy=%d\n",
                       unsigned(kHttpPort), instanceName, mdnsHost,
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
        Serial.print("mode=");
        Serial.print(apMode ? "ap" : "sta");
        Serial.print(" connected=");
        Serial.print(WiFi.status() == WL_CONNECTED ? 1 : 0);
        Serial.print(" ssid=");
        Serial.print(apMode ? apSsid : (hasSavedWifi ? wifiCfg.ssid : "(none)"));
        Serial.print(" ip=");
        Serial.print(WiFi.localIP());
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
    if (apMode) return;
    if (WiFi.status() == WL_CONNECTED) {
        if (!servicesRunning) {
            WiFi.disablePowerSave();
            if (startNetworkServices(true)) {
                Serial.print("Wi-Fi restored: http://");
                Serial.println(WiFi.localIP());
            }
        }
        return;
    }
    if (servicesRunning) {
        Serial.println("Wi-Fi disconnected; stopping network services");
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
        Serial.println("No saved Wi-Fi config found. Starting SoftAP setup...");
        startSoftApSetup();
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
        if (httpListener >= 0) {
            FD_SET(httpListener, &rfds);
            if (httpListener > maxFd) maxFd = httpListener;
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
                if (httpListener >= 0 && FD_ISSET(httpListener, &rfds)) {
                    struct sockaddr_in cliAddr;
                    socklen_t cliLen = sizeof(cliAddr);
                    int client = lwip_accept(httpListener,
                                             reinterpret_cast<struct sockaddr*>(&cliAddr), &cliLen);
                    if (client >= 0) {
                        serveHttpClient(client);
                        lwip_close(client);
                    }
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
