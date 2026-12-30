#pragma once

#include <stdint.h>
#include <stddef.h>

// One BLE peripheral per board. Call from one task (normally Arduino loop).
class BW16BLETouch {
public:
    enum class Units { Hid, Pixels };
    enum class Easing : uint8_t { Linear, EaseInOut, EaseIn, EaseOut };

    static constexpr uint8_t maxContacts = 2;
    static constexpr size_t maxAsyncPathPoints = 16;

    // travelMs is measured from the preceding point; the first point uses zero.
    // holdMs keeps the finger down at this point after arrival.
    struct PathPoint {
        int32_t x;
        int32_t y;
        uint16_t travelMs;
        uint16_t holdMs;
    };

    static bool begin(const char* deviceName = "BW16 Touch",
                      const char* manufacturer = "BW16BLETouch");
    static bool isConnected();
    // True once the active BLE link is encrypted (including Just Works pairing).
    static bool isAuthenticated();
    // True when the link is encrypted and the host has enabled HID input notifications.
    static bool isReady();
    static void end();

    // Current BLE connection interval in milliseconds, or 0.0f when disconnected.
    static float connIntervalMs();
    // Request a BLE connection parameter update (interval in ms, 7.5..4000.0).
    static bool requestConnInterval(float minMs = 7.5f, float maxMs = 15.0f,
                                    uint16_t latency = 0, uint16_t timeoutMs = 4000);

    // Battery level percentage reported by the Battery Service (0..100, default 100).
    static bool setBatteryLevel(uint8_t level);

    // Number of bonded hosts stored in flash (0 when BLE is not running).
    static uint8_t bondCount();
    // Disconnects any active link and erases all stored BLE bond keys.
    static bool clearBonds();

    // Dimensions of the screenshot in its current orientation.
    static bool setScreenResolution(uint16_t width, uint16_t height);
    static bool setRotation(uint16_t clockwiseDegrees);

    // Hid uses 0..32767 on each axis. Pixels uses 0..width-1, 0..height-1.
    // Single-finger press/moveTo/release operate on finger 0.
    static bool press(int32_t x, int32_t y, Units units = Units::Hid);
    static bool moveTo(int32_t x, int32_t y, Units units = Units::Hid);
    static bool release();
    // Low-level multi-finger contact control (fingerId: 0..maxContacts-1).
    static bool pressFinger(uint8_t fingerId, int32_t x, int32_t y, Units units = Units::Hid);
    static bool moveFinger(uint8_t fingerId, int32_t x, int32_t y, Units units = Units::Hid);
    static bool releaseFinger(uint8_t fingerId);
    static bool releaseAll();
    static bool tap(int32_t x, int32_t y, uint16_t holdMs = 60, Units units = Units::Hid);
    static bool doubleTap(int32_t x, int32_t y, uint16_t intervalMs = 120, Units units = Units::Hid);
    static bool longPress(int32_t x, int32_t y, uint16_t holdMs = 800, Units units = Units::Hid);
    static bool swipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                      uint16_t durationMs = 400, uint16_t steps = 20,
                      Units units = Units::Hid, Easing easing = Easing::Linear);
    static bool longPressDrag(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                              uint16_t holdMs = 800, uint16_t durationMs = 400,
                              uint16_t steps = 20, Units units = Units::Hid,
                              Easing easing = Easing::Linear);
    // Validates the complete path before pressing. The array must stay valid
    // and unchanged until the call returns. At least two points are required.
    static bool swipePath(const PathPoint* points, size_t count,
                          uint16_t stepsPerSegment = 20, Units units = Units::Hid,
                          Easing easing = Easing::Linear);
    // Symmetric horizontal two-finger pinch around (centerX, centerY).
    // startSpan < endSpan zooms in (spreads); startSpan > endSpan zooms out (pinches).
    static bool pinch(int32_t centerX, int32_t centerY, int32_t startSpan, int32_t endSpan,
                      uint16_t durationMs = 400, uint16_t steps = 20,
                      Units units = Units::Hid, Easing easing = Easing::Linear);
    // Parallel two-finger swipe spaced perpendicular to the motion vector.
    static bool twoFingerSwipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                               int32_t fingerSpan, uint16_t durationMs = 400,
                               uint16_t steps = 20, Units units = Units::Hid,
                               Easing easing = Easing::Linear);

    // Non-blocking gestures. Drive them by calling update() regularly in loop().
    static bool startTap(int32_t x, int32_t y, uint16_t holdMs = 60, Units units = Units::Hid);
    static bool startDoubleTap(int32_t x, int32_t y, uint16_t intervalMs = 120,
                               Units units = Units::Hid);
    static bool startLongPress(int32_t x, int32_t y, uint16_t holdMs = 800,
                               Units units = Units::Hid);
    static bool startSwipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                           uint16_t durationMs = 400, uint16_t steps = 20,
                           Units units = Units::Hid, Easing easing = Easing::Linear);
    static bool startLongPressDrag(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                   uint16_t holdMs = 800, uint16_t durationMs = 400,
                                   uint16_t steps = 20, Units units = Units::Hid,
                                   Easing easing = Easing::Linear);
    // Copies up to maxAsyncPathPoints mapped waypoints internally; the caller's
    // array need not outlive the call. At least two points are required.
    static bool startSwipePath(const PathPoint* points, size_t count,
                               uint16_t stepsPerSegment = 20, Units units = Units::Hid,
                               Easing easing = Easing::Linear);
    static bool startPinch(int32_t centerX, int32_t centerY, int32_t startSpan, int32_t endSpan,
                           uint16_t durationMs = 400, uint16_t steps = 20,
                           Units units = Units::Hid, Easing easing = Easing::Linear);
    static bool startTwoFingerSwipe(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                    int32_t fingerSpan, uint16_t durationMs = 400,
                                    uint16_t steps = 20, Units units = Units::Hid,
                                    Easing easing = Easing::Linear);

    // Advances any active non-blocking gesture and BLE link housekeeping.
    // Returns true while a gesture remains in progress.
    static bool update();
    // Cancels an active non-blocking gesture, releasing any active contact.
    // Returns true if an active gesture was cancelled, false when idle.
    static bool cancel();
    // True while a non-blocking gesture is in progress on the active BLE link.
    static bool isBusy();

    static bool pressPixel(int32_t x, int32_t y) { return press(x, y, Units::Pixels); }
    static bool moveToPixel(int32_t x, int32_t y) { return moveTo(x, y, Units::Pixels); }
    static bool pressFingerPixel(uint8_t fingerId, int32_t x, int32_t y) {
        return pressFinger(fingerId, x, y, Units::Pixels);
    }
    static bool moveFingerPixel(uint8_t fingerId, int32_t x, int32_t y) {
        return moveFinger(fingerId, x, y, Units::Pixels);
    }
    static bool tapPixel(int32_t x, int32_t y, uint16_t holdMs = 60) {
        return tap(x, y, holdMs, Units::Pixels);
    }
    static bool doubleTapPixel(int32_t x, int32_t y, uint16_t intervalMs = 120) {
        return doubleTap(x, y, intervalMs, Units::Pixels);
    }
    static bool longPressPixel(int32_t x, int32_t y, uint16_t holdMs = 800) {
        return longPress(x, y, holdMs, Units::Pixels);
    }
    static bool swipePixel(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                           uint16_t durationMs = 400, uint16_t steps = 20,
                           Easing easing = Easing::Linear) {
        return swipe(x1, y1, x2, y2, durationMs, steps, Units::Pixels, easing);
    }
    static bool longPressDragPixel(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                   uint16_t holdMs = 800, uint16_t durationMs = 400,
                                   uint16_t steps = 20, Easing easing = Easing::Linear) {
        return longPressDrag(x1, y1, x2, y2, holdMs, durationMs, steps, Units::Pixels, easing);
    }
    static bool swipePathPixel(const PathPoint* points, size_t count,
                               uint16_t stepsPerSegment = 20,
                               Easing easing = Easing::Linear) {
        return swipePath(points, count, stepsPerSegment, Units::Pixels, easing);
    }
    static bool pinchPixel(int32_t centerX, int32_t centerY, int32_t startSpan, int32_t endSpan,
                           uint16_t durationMs = 400, uint16_t steps = 20,
                           Easing easing = Easing::Linear) {
        return pinch(centerX, centerY, startSpan, endSpan, durationMs, steps, Units::Pixels, easing);
    }
    static bool twoFingerSwipePixel(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                    int32_t fingerSpan, uint16_t durationMs = 400,
                                    uint16_t steps = 20, Easing easing = Easing::Linear) {
        return twoFingerSwipe(x1, y1, x2, y2, fingerSpan, durationMs, steps, Units::Pixels, easing);
    }
    static bool startTapPixel(int32_t x, int32_t y, uint16_t holdMs = 60) {
        return startTap(x, y, holdMs, Units::Pixels);
    }
    static bool startDoubleTapPixel(int32_t x, int32_t y, uint16_t intervalMs = 120) {
        return startDoubleTap(x, y, intervalMs, Units::Pixels);
    }
    static bool startLongPressPixel(int32_t x, int32_t y, uint16_t holdMs = 800) {
        return startLongPress(x, y, holdMs, Units::Pixels);
    }
    static bool startSwipePixel(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                uint16_t durationMs = 400, uint16_t steps = 20,
                                Easing easing = Easing::Linear) {
        return startSwipe(x1, y1, x2, y2, durationMs, steps, Units::Pixels, easing);
    }
    static bool startLongPressDragPixel(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                        uint16_t holdMs = 800, uint16_t durationMs = 400,
                                        uint16_t steps = 20, Easing easing = Easing::Linear) {
        return startLongPressDrag(x1, y1, x2, y2, holdMs, durationMs, steps, Units::Pixels, easing);
    }
    static bool startSwipePathPixel(const PathPoint* points, size_t count,
                                    uint16_t stepsPerSegment = 20,
                                    Easing easing = Easing::Linear) {
        return startSwipePath(points, count, stepsPerSegment, Units::Pixels, easing);
    }
    static bool startPinchPixel(int32_t centerX, int32_t centerY, int32_t startSpan, int32_t endSpan,
                                uint16_t durationMs = 400, uint16_t steps = 20,
                                Easing easing = Easing::Linear) {
        return startPinch(centerX, centerY, startSpan, endSpan, durationMs, steps,
                          Units::Pixels, easing);
    }
    static bool startTwoFingerSwipePixel(int32_t x1, int32_t y1, int32_t x2, int32_t y2,
                                         int32_t fingerSpan, uint16_t durationMs = 400,
                                         uint16_t steps = 20, Easing easing = Easing::Linear) {
        return startTwoFingerSwipe(x1, y1, x2, y2, fingerSpan, durationMs, steps,
                                   Units::Pixels, easing);
    }
};
