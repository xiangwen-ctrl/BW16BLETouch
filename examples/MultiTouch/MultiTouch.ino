#include <BW16BLETouch.h>

BW16BLETouch touch;

// Generic 1080 x 2400 touch-test surface coordinates.
// Edit the resolution and spans to match your Android display.
void setup() {
    Serial.begin(115200);
    touch.setScreenResolution(1080, 2400);
    touch.begin();
    Serial.println("Pair and open a multi-touch test app (e.g. tools/gesture-lab).");
    Serial.println("i = zoom in | o = zoom out | u = 2-finger swipe up | d = swipe down | m = manual 2-finger | c = cancel");
}

void loop() {
    touch.update();
    if (Serial.available()) {
        bool ok = false;
        switch (Serial.read()) {
            case 'i':
                ok = touch.startPinchPixel(540, 1200, 220, 760, 500, 25,
                                           BW16BLETouch::Easing::EaseInOut);
                break;
            case 'o':
                ok = touch.startPinchPixel(540, 1200, 760, 220, 500, 25,
                                           BW16BLETouch::Easing::EaseInOut);
                break;
            case 'u':
                ok = touch.startTwoFingerSwipePixel(540, 1650, 540, 750, 240, 500, 25,
                                                    BW16BLETouch::Easing::EaseInOut);
                break;
            case 'd':
                ok = touch.startTwoFingerSwipePixel(540, 750, 540, 1650, 240, 500, 25,
                                                    BW16BLETouch::Easing::EaseInOut);
                break;
            case 'm':
                // Low-level per-finger contact primitives for custom trajectories.
                ok = touch.pressFingerPixel(0, 420, 1200) &&
                     touch.pressFingerPixel(1, 660, 1200);
                if (ok) {
                    delay(120);
                    ok = touch.moveFingerPixel(0, 320, 1100) &&
                         touch.moveFingerPixel(1, 760, 1300);
                    delay(120);
                    ok = touch.releaseAll() && ok;
                } else {
                    touch.releaseAll();
                }
                break;
            case 'c':
                ok = touch.cancel();
                break;
            default:
                return;
        }
        Serial.println(ok ? "OK" : "ERR check connection or busy state");
    }
    delay(1);
}
