#include <BW16BLETouch.h>
#include <stdlib.h>
#include <string.h>

BW16BLETouch touch;
const char help[] =
    "status | info | cancel | clearbonds | interval MIN MAX | size W H | rotation DEG | "
    "pixel X Y | tap X Y | longpress X Y MS | "
    "swipe X1 Y1 X2 Y2 MS STEPS [easing] | "
    "pinch|pinchpx CX CY S1 S2 MS STEPS [easing] | "
    "twoswipe|twoswipepx X1 Y1 X2 Y2 SPAN MS STEPS [easing]";

bool parseEasing(const char* name, BW16BLETouch::Easing& out) {
    if (!name || !strcmp(name, "linear")) { out = BW16BLETouch::Easing::Linear; return true; }
    if (!strcmp(name, "easeinout")) { out = BW16BLETouch::Easing::EaseInOut; return true; }
    if (!strcmp(name, "easein")) { out = BW16BLETouch::Easing::EaseIn; return true; }
    if (!strcmp(name, "easeout")) { out = BW16BLETouch::Easing::EaseOut; return true; }
    return false;
}

void execute(char* line) {
    char* cmd = strtok(line, " \t");
    if (!cmd) return;
    uint16_t args[7];
    unsigned count = 0;
    const char* trailing = NULL;
    const bool acceptsEasing6 = !strcmp(cmd, "swipe") || !strcmp(cmd, "pinch") || !strcmp(cmd, "pinchpx");
    const bool acceptsEasing7 = !strcmp(cmd, "twoswipe") || !strcmp(cmd, "twoswipepx");
    for (char* token = strtok(NULL, " \t"); token; token = strtok(NULL, " \t")) {
        if (((acceptsEasing6 && count == 6) || (acceptsEasing7 && count == 7)) && !trailing) {
            trailing = token;
            continue;
        }
        char* end;
        unsigned long value = strtoul(token, &end, 10);
        if (*token < '0' || *token > '9' || *end || value > 65535 || count == 7 || trailing) {
            Serial.println("ERR invalid argument");
            return;
        }
        args[count++] = uint16_t(value);
    }
    bool ok;
    if (!strcmp(cmd, "status") && !count) {
        Serial.println(touch.isConnected() ? "connected" : "disconnected");
        return;
    } else if (!strcmp(cmd, "info") && !count) {
        Serial.print("connected=");
        Serial.print(touch.isConnected() ? 1 : 0);
        Serial.print(" auth=");
        Serial.print(touch.isAuthenticated() ? 1 : 0);
        Serial.print(" ready=");
        Serial.print(touch.isReady() ? 1 : 0);
        Serial.print(" busy=");
        Serial.print(touch.isBusy() ? 1 : 0);
        Serial.print(" interval_ms=");
        Serial.print(touch.connIntervalMs(), 2);
        Serial.print(" bonds=");
        Serial.println(touch.bondCount());
        return;
    } else if (!strcmp(cmd, "cancel") && !count) {
        ok = touch.cancel();
    } else if (!strcmp(cmd, "clearbonds") && !count) {
        ok = touch.clearBonds();
    } else if (!strcmp(cmd, "interval") && count == 2) {
        ok = touch.requestConnInterval(float(args[0]), float(args[1]));
    } else if (!strcmp(cmd, "size") && count == 2) {
        ok = touch.setScreenResolution(args[0], args[1]);
    } else if (!strcmp(cmd, "rotation") && count == 1) {
        ok = touch.setRotation(args[0]);
    } else if (!strcmp(cmd, "pixel") && count == 2) {
        ok = touch.startTapPixel(args[0], args[1]);
    } else if (!strcmp(cmd, "tap") && count == 2) {
        ok = touch.startTap(args[0], args[1]);
    } else if (!strcmp(cmd, "longpress") && count == 3) {
        ok = touch.startLongPress(args[0], args[1], args[2]);
    } else if (!strcmp(cmd, "swipe") && count == 6) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            Serial.println("ERR invalid easing");
            return;
        }
        ok = touch.startSwipe(args[0], args[1], args[2], args[3], args[4], args[5],
                              BW16BLETouch::Units::Hid, easing);
    } else if ((!strcmp(cmd, "pinch") || !strcmp(cmd, "pinchpx")) && count == 6) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            Serial.println("ERR invalid easing");
            return;
        }
        const BW16BLETouch::Units units = !strcmp(cmd, "pinchpx")
                                              ? BW16BLETouch::Units::Pixels
                                              : BW16BLETouch::Units::Hid;
        ok = touch.startPinch(args[0], args[1], args[2], args[3], args[4], args[5], units, easing);
    } else if ((!strcmp(cmd, "twoswipe") || !strcmp(cmd, "twoswipepx")) && count == 7) {
        BW16BLETouch::Easing easing = BW16BLETouch::Easing::Linear;
        if (!parseEasing(trailing, easing)) {
            Serial.println("ERR invalid easing");
            return;
        }
        const BW16BLETouch::Units units = !strcmp(cmd, "twoswipepx")
                                              ? BW16BLETouch::Units::Pixels
                                              : BW16BLETouch::Units::Hid;
        ok = touch.startTwoFingerSwipe(args[0], args[1], args[2], args[3], args[4],
                                       args[5], args[6], units, easing);
    } else {
        Serial.println(help);
        return;
    }
    Serial.println(ok ? "OK" : "ERR check connection, bounds or state");
}

void setup() {
    Serial.begin(115200);
    touch.begin();
    Serial.println(help);
}

void loop() {
    touch.update();
    static char line[128];
    static size_t used = 0;
    static bool discard = false;
    while (Serial.available()) {
        int c = Serial.read();
        if (c == '\r' || c == '\n') {
            line[used] = 0;
            if (discard) Serial.println("ERR invalid line");
            else execute(line);
            used = 0;
            discard = false;
        } else if (c <= 0 || used >= sizeof(line) - 1) {
            discard = true;
        } else {
            line[used++] = char(c);
        }
    }
    delay(1);
}
