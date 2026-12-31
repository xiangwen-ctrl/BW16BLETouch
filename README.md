# BW16BLETouch

English · [简体中文](README_zh.md) · [Changelog](CHANGELOG.md)

Use an Ai-Thinker BW16 (RTL8720DN / AmebaD) as a **single- and two-finger Bluetooth LE HID touchscreen** for Android. Send blocking or non-blocking taps, double taps, holds, drags, timed waypoint paths, pinch-to-zoom, and two-finger parallel swipes from an Arduino sketch using either absolute HID coordinates or pixels from a full-screen screenshot.

## Architecture

```mermaid
flowchart LR
    A["Arduino Sketch<br/>BasicTouch / MultiTouch<br/>Serial / HTTP / TCP"] --> B["BW16BLETouch API<br/>Coord & Rotation Map<br/>Zero-Heap Easing Engine"]
    B --> C["AmebaD BLE HOGP<br/>13B 2-Finger Input (ID 1)<br/>Feature MaxContacts=2 (ID 2)"]
    C -->|"BLE 5.0 LE SC<br/>7.5–15 ms interval"| D["Android Host<br/>Linux hid-multitouch<br/>ABS_MT_SLOT 0..1"]
```

## Tap the screen from your sketch

```cpp
#include <BW16BLETouch.h>

BW16BLETouch touch;

void setup() {
    Serial.begin(115200);
    touch.begin("BW16 Touch", "My Device");
}

void loop() {
    if (Serial.available() && Serial.read() == 't') {
        if (touch.tap(16384, 16384)) {
            Serial.println("Tap submitted");
        } else {
            Serial.println("Check the Bluetooth connection");
        }
    }
    delay(1);
}
```

1. Install the Realtek **AmebaD 3.1.7** (or **3.2.0**) board package and select **Ai-Thinker BW16 (RTL8720DN)**. The package provides AmebaBLE and WiFi. See the [Realtek setup guide](https://ameba-doc-arduino-sdk.readthedocs-hosted.com/en/latest/ameba_d/bw16-typeb/Getting_Started/Getting%20Started%20with%20BW16.html).
2. Download `BW16BLETouch-1.0.0.zip` from the [release page](https://github.com/xiangwen-ctrl/BW16BLETouch/releases/tag/v1.0.0) (or install via Arduino Library Manager once listed). In Arduino IDE choose **Sketch → Include Library → Add .ZIP Library**. For manual installation, put the repository under the sketchbook's `libraries/BW16BLETouch` directory with `library.properties` directly inside.
3. Upload the sketch and reset the board. Pair **BW16 Touch** in Android's Bluetooth settings (if upgrading from v0.x, **forget and re-pair once** so Android refreshes the new 2-finger HID Report Map). Open a drawing or touch-test app.
4. Set Serial Monitor to **115200** and send `t` to tap the center. Call the same method from a button or timer in your own sketch.

### Work in screenshot pixels

For a 1080 × 2400 screenshot, call `touch.setScreenResolution(1080, 2400)` during setup. In an event handler, choose the gesture you need:

```cpp
touch.tapPixel(540, 1200);
touch.doubleTapPixel(540, 1200);                  // 120 ms between taps
touch.longPressPixel(270, 840, 800);               // hold for 800 ms
touch.swipePixel(180, 1600, 900, 1600, 600, 30);   // swipe right in 30 steps
```

### Hold before dragging, or follow a path

```cpp
// Uses the configured screenshot resolution.
touch.longPressDragPixel(540, 900, 540, 1500, 850, 900, 45);

const BW16BLETouch::PathPoint route[] = {
    // X, Y, travel from previous point (ms), hold after arrival (ms)
    {180, 1500,   0, 850},
    {820, 1450, 900, 600},
    {350,  900, 900,   0},
    {900,  850, 900,   0}
};
touch.swipePathPixel(route, sizeof(route) / sizeof(route[0]), 45);
```

`longPressDrag()` takes start/end coordinates, then `holdMs=800`, `durationMs=400`, `steps=20`, optional `Units`, and optional `Easing` (`Linear` by default, or `EaseInOut`, `EaseIn`, `EaseOut`). `longPressDragPixel()` takes the same arguments with pixel coordinates. A zero hold is allowed.

`swipePath(points, count, stepsPerSegment=20, units=Units::Hid, easing=Easing::Linear)` and `swipePathPixel(points, count, stepsPerSegment=20, easing=Easing::Linear)` keep one contact down for the entire route. Each `PathPoint` contains signed 32-bit X/Y and unsigned 16-bit `travelMs`/`holdMs`. The first travel time must be zero; every later travel time must be at least `stepsPerSegment`, which must be positive. At least two points are required. Holds can be zero, including the first and last holds. The example holds initially, moves to the next point, pauses there, reverses direction and finally releases.

The entire route is validated before pressing. For blocking `swipePath()`, keep the array valid and unchanged until the call returns. Each segment uses the configured `Easing` curve (`Linear` by default) with the same step count on each segment. A disconnect aborts the remaining route; a new connection requires a new gesture.

### Non-blocking gestures and easing curves

When your sketch also serves Wi-Fi sockets, parses serial commands, or needs to cancel a gesture mid-flight, start gestures with the `start*` methods and drive them from `loop()` using `touch.update()`:

```cpp
void loop() {
    touch.update(); // Advances active gestures and BLE link housekeeping.
    // ... handle Wi-Fi, buttons, or serial commands without blocking ...
}

// Start an S-curve swipe and cancel it early if needed:
touch.startSwipePixel(180, 1600, 900, 1600, 600, 30, BW16BLETouch::Easing::EaseInOut);
if (shouldStop && touch.isBusy()) {
    touch.cancel(); // Lifts the active contact immediately and clears gesture state.
}
```

`startSwipePath()` copies up to `BW16BLETouch::maxAsyncPathPoints` (`16`) mapped waypoints into a static internal buffer (zero heap allocation), so the caller's array does not need to outlive the call. Blocking `swipePath()` continues to support arbitrary waypoint counts.

### Two-finger multi-touch (pinch & two-finger swipe)

```cpp
// Zoom in (spread) and zoom out (pinch) around (540, 1200) on a 1080 x 2400 screen:
touch.pinchPixel(540, 1200, 220, 760, 500, 25, BW16BLETouch::Easing::EaseInOut);
touch.pinchPixel(540, 1200, 760, 220, 500, 25, BW16BLETouch::Easing::EaseInOut);

// Two-finger parallel swipe upward with 240 px finger separation:
touch.twoFingerSwipePixel(540, 1650, 540, 750, 240, 500, 25, BW16BLETouch::Easing::EaseInOut);

// Non-blocking equivalents (driven by touch.update(), cancellable via touch.cancel()):
touch.startPinchPixel(540, 1200, 220, 760, 500, 25, BW16BLETouch::Easing::EaseInOut);
touch.startTwoFingerSwipePixel(540, 1650, 540, 750, 240, 500, 25);

// Low-level per-finger contact primitives (fingerId 0 or 1) for custom trajectories:
touch.pressFingerPixel(0, 420, 1200);
touch.pressFingerPixel(1, 660, 1200);
touch.moveFingerPixel(0, 320, 1100);
touch.moveFingerPixel(1, 760, 1300);
touch.releaseAll(); // Lifts both fingers simultaneously in one HID frame.
```

`pinch()` places two fingers horizontally symmetric around `(centerX, centerY)`: `startSpan < endSpan` spreads (zoom in), `startSpan > endSpan` contracts (zoom out). `twoFingerSwipe()` places two fingers separated by `fingerSpan` perpendicular to the swipe direction (horizontal spacing for vertical swipes, vertical spacing for horizontal swipes, perpendicular for diagonals). All four start/end coordinates are validated against bounds and rotation before pressing, and `cancel()` / `end()` / `clearBonds()` release both fingers simultaneously.

## API reference

All instances share the board's BLE peripheral, HID service and contact state. Make calls sequentially from one task. Blocking gesture methods (`tap`, `doubleTap`, `longPress`, `swipe`, `longPressDrag`, `swipePath`) block until completion or disconnect; non-blocking `start*` methods share the same state machine and are driven by `update()`.

| Method | Behavior |
| --- | --- |
| `begin(name, manufacturer)` | Starts the peripheral. Defaults to `"BW16 Touch"` and `"BW16BLETouch"`. Name and manufacturer accept 1–18 and 1–20 UTF-8 bytes respectively. Invalid arguments or a second call while running return false. |
| `isConnected()` | Reports BLE link state on peripheral connection slot 0. Allow time after pairing for Android to discover HID and subscribe, or poll `isReady()`. A stack disconnect invalidates the active contact even when the sketch makes no calls while offline. After reconnection, start a fresh press. |
| `isAuthenticated()` | Reports whether the active BLE link is encrypted (`sec_level != GAP_SEC_LEVEL_NO`). Because this peripheral uses Just Works pairing (no I/O capability), an encrypted Just Works or LE Secure Connections link returns true without MITM verification. |
| `isReady()` | Reports whether the link is encrypted and the host has enabled notifications on the HID touch input report (either live CCCD subscription or cached bonded CCCD). After remaining ready for 600 ms, automatically requests a 7.5–15 ms low-latency connection interval (up to 3 attempts spaced 1 s apart while the interval exceeds 15 ms, unless overridden by `requestConnInterval()`). |
| `connIntervalMs()` | Returns the active BLE connection interval in milliseconds (1.25 ms steps, e.g. `7.5`, `11.25`, `15.0`), or `0.0` when disconnected. |
| `requestConnInterval(minMs=7.5, maxMs=15.0, latency=0, timeoutMs=4000)` | Sends a BLE connection parameter update request (`7.5`–`4000.0` ms, `latency` 0–499, `timeoutMs` 100–32000 satisfying `timeoutMs > (1 + latency) * maxMs * 2`). The Android host makes the final decision; poll `connIntervalMs()` to observe the accepted value. |
| `setBatteryLevel(level)` | Sets the Battery Service level percentage (`0`–`100`, initialized to `100` in `begin()`). May be called before or after `begin()`. |
| `bondCount()` | Returns the number of bonded hosts stored in flash while BLE is running (0 before `begin()` or after `end()`). |
| `clearBonds()` | Releases any active contact, clears any active async gesture, disconnects the active link, and erases all stored BLE bond keys. Requires BLE to be running. |
| `end()` | Releases an active contact if possible, clears any active async gesture, disconnects and shuts down BLE. Resolution and rotation persist in RAM. |
| `setScreenResolution(w,h)` | Sets the current screenshot width and height, each from 1 to 32768. Required for pixel methods after a board reset. |
| `setRotation(degrees)` | Accepts 0 (default), 90, 180 or 270. Both mapping setters reject changes during an active press or async gesture. |
| `press(x,y)`, `moveTo(x,y)`, `release()` | Starts, moves, and lifts finger 0 at its last reported position. Rejected while `isBusy()` is true. |
| `pressFinger(id,x,y)`, `moveFinger(id,x,y)`, `releaseFinger(id)`, `releaseAll()` | Low-level per-finger control for `id` in `0..maxContacts-1` (`0` or `1`). Active contacts are packed densely into parallel HID frames; `releaseAll()` lifts all active fingers simultaneously. |
| `tap(x,y,holdMs=60)` | Press, hold for the specified time, then release. |
| `doubleTap(x,y,intervalMs=120)` | Two 60 ms taps. The interval runs from the first release to the second press. |
| `longPress(x,y,holdMs=800)` | Holds for the requested duration. Android and the target app determine the long-press threshold. |
| `longPressDrag(x1,y1,x2,y2,holdMs=800,durationMs=400,steps=20,units=Hid,easing=Linear)` | Holds at the start, moves continuously with the selected `Easing` curve, then releases. |
| `swipePath(points,count,stepsPerSegment=20,units=Hid,easing=Linear)` | Validates and follows all waypoints with per-point travel and holds; one press and one release. |
| `swipe(x1,y1,x2,y2,durationMs=400,steps=20,units=Hid,easing=Linear)` | Validates both endpoints, presses, moves with `Easing` (`Linear`, `EaseInOut`, `EaseIn`, `EaseOut`) and releases. Requires 1 ≤ steps ≤ durationMs. Start with 15–30 ms per step. |
| `pinch(cx,cy,startSpan,endSpan,durationMs=400,steps=20,units=Hid,easing=Linear)` | Validates all four finger endpoints, presses both fingers simultaneously, interpolates horizontally around `(cx, cy)` with `Easing`, and lifts both simultaneously. |
| `twoFingerSwipe(x1,y1,x2,y2,fingerSpan,durationMs=400,steps=20,units=Hid,easing=Linear)` | Validates all four finger endpoints spaced `fingerSpan` apart perpendicular to motion, moves both fingers in parallel with `Easing`, and lifts both simultaneously. |
| `startTap`, `startDoubleTap`, `startLongPress`, `startSwipe`, `startLongPressDrag`, `startSwipePath`, `startPinch`, `startTwoFingerSwipe` | Non-blocking counterparts of all timed single- and two-finger gestures (plus `*Pixel` shortcuts). Validate parameters, send the initial press, and return immediately. Drive to completion with `update()`. |
| `update()` | Advances any active non-blocking gesture and BLE link housekeeping. Returns `true` while a gesture remains in progress, `false` when idle or finished. |
| `cancel()` | Cancels an active non-blocking gesture, immediately lifting any active contact(s) (both fingers for two-finger gestures) at their last reported positions. Returns `true` if a gesture was cancelled, `false` when idle. |
| `isBusy()` | Returns `true` while a non-blocking gesture is in progress on the active BLE link. |

Coordinates default to `BW16BLETouch::Units::Hid`, and movement curves default to `BW16BLETouch::Easing::Linear`. Each method taking coordinates also accepts `Units::Pixels` (use `using Units = BW16BLETouch::Units; using Easing = BW16BLETouch::Easing;`). The equivalent pixel shortcuts are `pressPixel`, `moveToPixel`, `pressFingerPixel`, `moveFingerPixel`, `tapPixel`, `doubleTapPixel`, `longPressPixel`, `swipePixel`, `longPressDragPixel`, `swipePathPixel`, `pinchPixel`, `twoFingerSwipePixel`, and `startTapPixel`, `startDoubleTapPixel`, `startLongPressPixel`, `startSwipePixel`, `startLongPressDragPixel`, `startSwipePathPixel`, `startPinchPixel`, `startTwoFingerSwipePixel`. They use the same timing and easing defaults; `release()`, `releaseFinger()`, `releaseAll()`, `update()`, `cancel()`, and `isBusy()` work with either coordinate system.

Times and step counts are unsigned 16-bit integers. A successful gesture call means the reports were submitted to the local BLE stack. AmebaBLE provides no Android delivery acknowledgement. Invalid coordinates, missing pixel dimensions, incompatible contact state and detected disconnects return false. After an invalid move, call `release()` to lift at the last valid position.

## Coordinates and rotation

HID coordinates run from 0 to 32767 independently on each axis. The origin is the top left, with X increasing to the right and Y down. Pixel coordinates are zero-based. Use the dimensions of the full screenshot in its current orientation, including any system bars. Add the offset of a cropped image or rescale a resized image before sending its coordinates.

The library maps a pixel to the center of its HID interval using integer division: `((2 * pixel + 1) * 16384) / extent`. Start with rotation 0. If Android already accounts for the display orientation, only update the screenshot dimensions. When compensation is needed, specify the screenshot's clockwise rotation relative to the native HID frame.

| Degrees | HID output for screenshot coordinates (u, v), with M = 32767 |
| --- | --- |
| 0 | u, v |
| 90 | v, M − u |
| 180 | M − u, M − v |
| 270 | M − v, u |

Check the center and two asymmetric points, for example (20%, 40%) and (80%, 30%). The center alone looks correct even with swapped or reversed axes.

## Examples

Open **File → Examples → BW16BLETouch** in Arduino IDE.

- [BasicTouch](examples/BasicTouch/BasicTouch.ino) waits two seconds after detecting a connection, then demonstrates a tap, a long press and a swipe once per connection.
- [AdvancedGestures](examples/AdvancedGestures/AdvancedGestures.ino) demonstrates a hold-then-drag, a polyline, and a path with an initial hold and an intermediate pause. Edit the generic screenshot dimensions and points for your target. Send `d`, `p` or `h` over Serial Monitor.
- [MultiTouch](examples/MultiTouch/MultiTouch.ino) demonstrates non-blocking two-finger zoom-in (`i`), zoom-out (`o`), two-finger parallel swipe up/down (`u` / `d`), manual per-finger control (`m`), and mid-flight cancellation (`c`) over Serial Monitor.
- [SerialCommand](examples/SerialCommand/SerialCommand.ino) accepts one command per line at 115200 baud and drives gestures non-blockingly via `touch.update()`. Try `status`, `info`, `size 1080 2400`, then `pixel 540 1200`, `pinchpx 540 1200 220 760 500 25 easeinout`, or `twoswipepx 540 1650 540 750 240 500 25 easeinout`. Other commands are `cancel`, `clearbonds`, `interval MIN MAX`, `rotation DEG`, `tap X Y`, `longpress X Y MS`, `swipe X1 Y1 X2 Y2 MS STEPS [easing]`, `pinch`, and `twoswipe`.
- [WiFiHttpControl](examples/WiFiHttpControl/WiFiHttpControl.ino) stores Wi-Fi credentials in `FlashMemory` (no hardcoded SSID/password; compatible with AmebaD 3.1.7 and 3.2.0 and isolated from BLE bond storage). On first boot it starts SoftAP `BW16-Touch-Setup` (`http://192.168.1.1`) for web provisioning; Serial commands (`wifi <ssid> [password]`, `wifi status`, `wifi clear`, `clearbonds`) are always available. In station mode it automatically reconnects on Wi-Fi drop, advertises `_http._tcp` / `_bw16touch._tcp` over mDNS (`Ameba_XXXXXX.local`, instance `bw16-touch-XXXX`), answers UDP LAN discovery (`BW16TOUCH_DISCOVER` on port `4210`), and executes single- and two-finger gestures non-blockingly with `POST /cancel` and `GET /status`.
- [WiFiTcpControl](examples/WiFiTcpControl/WiFiTcpControl.ino) provides a low-latency persistent TCP line protocol on port `4211` (`TCP_NODELAY`) sharing the same `FlashMemory` Wi-Fi configuration, auto-reconnect, mDNS (`_bw16touch._tcp`), and UDP discovery (`4210`). Supports `ping`, `status`, `info`, `cancel`, `clearbonds`, `interval`, `size`, `rotation`, raw `press`/`move`/`release`/`releaseall`, and non-blocking `tap`/`pixel`/`doubletap`/`longpress`/`swipe`/`drag`/`pinch`/`pinchpx`/`twoswipe`/`twoswipepx` with easing.

### Local HTTP interface

`GET /` serves the control page (or Wi-Fi setup page in SoftAP mode) and `GET /status` returns JSON BLE/Wi-Fi state. Send a `POST` with an empty body to any path below. All numeric arguments are unsigned decimal integers. Replace the example IP with the board's IP or `Ameba_XXXXXX.local`.

| Gesture | HID path | Pixel path |
| --- | --- | --- |
| Tap | `/tap/X/Y` | `/px/W/H/tap/X/Y` |
| Long press | `/longpress/X/Y/MS` | `/px/W/H/longpress/X/Y/MS` |
| Swipe | `/swipe/X1/Y1/X2/Y2/MS/STEPS[/{easing}]` | `/px/W/H/swipe/X1/Y1/X2/Y2/MS/STEPS[/{easing}]` |
| Pinch | `/pinch/CX/CY/S1/S2/MS/STEPS[/{easing}]` | `/px/W/H/pinch/CX/CY/S1/S2/MS/STEPS[/{easing}]` |
| Two-finger swipe | `/twoswipe/X1/Y1/X2/Y2/SPAN/MS/STEPS[/{easing}]` | `/px/W/H/twoswipe/X1/Y1/X2/Y2/SPAN/MS/STEPS[/{easing}]` |
| Cancel | `/cancel` | `/cancel` |

```sh
curl -X POST http://192.168.1.50/px/1080/2400/tap/540/1200
curl -X POST http://192.168.1.50/px/1080/2400/longpress/270/840/800
curl -X POST http://192.168.1.50/px/1080/2400/swipe/180/1600/900/1600/600/30/easeinout
curl -X POST http://192.168.1.50/px/1080/2400/pinch/540/1200/220/760/500/25/easeinout
curl -X POST http://192.168.1.50/px/1080/2400/twoswipe/540/1650/540/750/240/500/25/easeinout
curl -X POST http://192.168.1.50/cancel
```

Each pixel request supplies its own W and H. MS is 1–65535. Optional `{easing}` accepts `linear` (default), `easeinout`, `easein`, or `easeout`. By default requests start non-blockingly and return HTTP 200 immediately so `/cancel` can interrupt an active gesture; append `?sync=1` to wait until the gesture finishes. HTTP 400 indicates invalid parameters, 404 an unknown route, and 409 a busy or unavailable touch device. The example uses unauthenticated HTTP on a trusted LAN.

## Gesture acceptance page

Open [tools/gesture-lab/index.html](tools/gesture-lab/index.html) in the Android browser, or serve it on your LAN. The [tool instructions](tools/gesture-lab/README.md) cover screen coordinate calibration, pass/fail thresholds and automated Chrome CDP checks (**228 cases** across three viewports, including exact `249/250/251 ms` two-finger sync boundaries). The page checks six tasks: long-press reordering, a continuous polyline, a hold/pause/reversal route, two-finger zoom in (`≥ 1.8×`), two-finger zoom out (`≤ 0.55×`), and two-finger parallel swipe. Exported JSON includes per-pointer IDs, event timestamps, screen coordinates, scale ratios and verdicts.

## Troubleshooting

- **Connected but no touches.** Enable the input-device option if Android offers it, allow HID discovery to complete, and use Android's **Pointer location** or a drawing app to check events on the active display.
- **Old HID profile after reflashing.** Forget the board in Bluetooth settings, reset it and pair again. If needed, toggle Bluetooth. Clearing system Bluetooth storage on devices that allow it can also remove other pairings.
- **Offset or rotated touches.** Recheck the full screenshot dimensions, restore rotation 0, and test the three points above.
- **Upload or serial trouble.** Close terminals holding the USB port. For manual download mode, hold BURN, press and release RST, then release BURN. Reset after uploading. Select 115200 baud and a newline for the serial example.

## Tested compatibility

| Board and core | Android host | Hardware checks |
| --- | --- | --- |
| Ai-Thinker BW16-Kit, AmebaD 3.1.7 | Xiaomi Pad 6 Pro, 1800 × 2880 portrait | Pixel taps, holds and swipes over serial; all three gestures from a browser and direct HTTP requests on a 5 GHz LAN; `longPressDragPixel()` and `swipePathPixel()` acceptance routes. |
| Ai-Thinker BW16-Kit, AmebaD 3.2.0-build20260109 | Xiaomi Pad 6 Pro (Android 15), 1800 × 2880 portrait | LE Secure Connections (`GAP_SEC_LEVEL_SC_UNAUTHEN`), `isReady()` CCCD detection, automatic 15.00 ms / manual 11.25 ms connection interval negotiation, `bondCount()` / `clearBonds()`, 10/10 rapid `end()` → `begin()` lifecycle cycles, 10/10 automatic reconnection on cold reboot and `end()` → `begin()`, all 4 easing curves and mid-swipe `cancel()`, `FlashMemory` Wi-Fi provisioning + SoftAP/STA reboot coexistence, and **v1.0.0 two-finger multi-touch** (`hid-multitouch` `ABS_MT_SLOT 0..1`, `pinch`, `twoFingerSwipe`, mid-pinch dual-slot `cancel()`, and `tools/gesture-lab/` browser acceptance). |

Across the six network gesture tests the largest per-axis endpoint difference reported by the tablet was 0.5 screen pixels. Calibrate each new display independently. The packaged longPressDragPixel() and swipePathPixel() APIs also passed long-press reordering, a four-point polyline, and a hold/reversal/pause route on the same host. The first movement in the drag was recorded at 903 ms with an 850 ms configured initial hold. The combined route recorded 686 ms inside gate 2 with a 600 ms configured hold; this includes movement inside the gate radius. Each gesture used one pointer ID from press through release.

**Connection interval & security.** On the Xiaomi Pad 6 Pro (Android 15) with AmebaD `3.2.0-build20260109`, pairing negotiated LE Secure Connections Just Works (`GAP_SEC_LEVEL_SC_UNAUTHEN`, `0x07`) with an initial 30.00 ms connection interval. Polling `isReady()` automatically negotiated **15.00 ms** on 10/10 reconnections; calling `requestConnInterval(7.5f, 7.5f)` manually negotiated **11.25 ms** (the lowest interval accepted by this Android host).

**Manual reconnection (v0.4.0 / AmebaD 3.1.7).** The paired tablet registered a tap at (450.49, 1400.45). On the same boot, the sketch called `end()`, confirmed the link was down, and called `begin()` again. After manually reconnecting the existing pairing, the tablet registered a second tap at (900.49, 1400.45) using the original pixel dimensions.

**Automatic reconnection.** Using `GAP_ADTYPE_FLAGS_GENERAL | BREDR_NOT_SUPPORTED`, 20–40 ms undirected advertising (`ADV_IND`), LE Secure Connections (`GAP_AUTHEN_BIT_SC_FLAG`), peripheral security request, and HID Info `0x03` (`RemoteWake | NormallyConnectable`) on AmebaD `3.2.0-build20260109` with Xiaomi Pad 6 Pro (Android 15), with no manual Bluetooth interaction:

| Reconnection test | Auto-reconnected & ready | Settled interval | Notes |
| --- | --- | --- | --- |
| Cold MCU reset (`sys_reset()`, 10 rounds) | **10 / 10** (3.74–4.72 s from boot) | — (tested before 600 ms settle fix; 15.00 ms on post-fix boot check) | 10 / 10 taps submitted immediately after `isReady()`. |
| Soft `end()` → `begin()` (10 rounds, fast undirected `ADV_IND`) | **10 / 10** (0.30–4.28 s after `begin()`) | **15.00 ms** (10 / 10) | 10 / 10 taps submitted; Android Input confirmed `DOWN`/`UP` delivery. |
| Directed advertising A/B (`ADV_HDC_DIRECT_IND` 1.5 s & `ADV_LDC_DIRECT_IND` 5.0 s → undirected fallback, 5 rounds each) | **0 / 10** in directed phase; **10 / 10** after undirected fallback | 30.00 ms (pre-fix test) | AmebaD disables LL Privacy (`F_BT_LE_PRIVACY_SUPPORT=0`), and Android rotates its RPA; directed packets to the resolved identity address were ignored until undirected `ADV_IND` resumed. The library therefore keeps fast undirected `ADV_IND`. |

In contrast, v0.4.0 (AmebaD 3.1.7, `GAP_ADTYPE_FLAGS_LIMITED`, 200–300 ms advertising, no LE SC / `RemoteWake`) achieved **0 / 10** automatic reconnections over 60 s windows on the same board and tablet. Reconnection behavior still depends on the Android vendor Bluetooth stack; forget and re-pair the device once after upgrading from v0.4.0 so the updated security and HID flags take effect.

**Non-blocking easing, cancellation & LAN HTTP/TCP (v0.6.0).** On the Xiaomi Pad 6 Pro (Android 15) with `SerialCommand` running `touch.update()` at 1 ms cadence (`15.00 ms` BLE interval), Android `getevent` verified all four curves (`linear`, `easeinout`, `easein`, `easeout`) over a `4000 → 28000` (`600 ms`, 30 steps) swipe with monotonic X progression, exact endpoints (`4000` and `28000`), and exact midpoint `16000` at 300 ms on `easeinout` (caching bonded CCCD lookups per connection epoch eliminated a ~33% FreeRTOS SysTick slowdown caused by repeated FTL flash reads during 1 kHz `update()` polling). Cancelling a `3000 ms` swipe mid-flight immediately delivered `BTN_TOUCH UP` at the current position (`X = 9696`) with `isBusy() == false`, followed by a clean `tap`. In `WiFiHttpControl`, SoftAP (`BW16-Touch-Setup`, `http://192.168.1.1`) web provisioning saved credentials to `FlashMemory`, rebooted cleanly into station mode with intact BLE bonds (`bonds = 1`, `ble_ready = 1`, `15.00 ms`), answered UDP `4210` discovery and mDNS (`_bw16touch._tcp` + `Ameba_XXXXXX.local`), and passed `GET /status` (`29.3 ms`), non-blocking `POST /px/.../swipe/.../easeinout` (`41.4 ms`), concurrent `409 Touch busy`, mid-swipe `POST /cancel` (`22.5 ms`, Android `BTN_TOUCH UP`), and `?sync=1` (`83.3 ms`). Flashing `WiFiTcpControl` reused the saved `FlashMemory` credentials directly, advertised `proto=tcp` over UDP/mDNS, achieved **4.77 ms min / 7.25 ms median / 10.04 ms p95** persistent TCP `ping` RTT (50 samples), delivered raw `press`/`move`/`release` streaming, and supported mid-swipe `info`/`ping`/`cancel` (`8.6–10.9 ms`) plus clean client replacement.

**Two-finger multi-touch (v1.0.0).** After forgetting the v0.x pairing and re-pairing once on Xiaomi Pad 6 Pro (Android 15) with AmebaD `3.2.0-build20260109` (`15.00 ms` settled interval), Linux `hid-multitouch` bound `BW16 Touch` with `ABS_MT_SLOT` `0..1`, `ABS_MT_POSITION_X/Y` `0..32767`, and `ABS_MT_TRACKING_ID` `0..65535`. Over `SerialCommand` + Android `getevent`, single-finger `tap` remained backward compatible (`max_concurrent = 1`), `pinch` zoom-out (`5000 → 17000`, `600 ms`, 30 steps, `easeinout`) delivered all 31/31 frames per slot (`13500 → 7500` and `18500 → 24500`, `max_concurrent = 2`) with simultaneous lift on both slots, `pinch` zoom-in (`18000 → 4000`) and vertical `twoFingerSwipe` (`24000 → 8000`, span `6000`) delivered exact endpoints on both slots, and mid-pinch `cancel` on a `3000 ms` pinch immediately sent `ABS_MT_TRACKING_ID ffffffff` on both slots (`X = 11840` / `20160`) + `BTN_TOUCH UP` with `isBusy() == false`. On-device browser acceptance in `tools/gesture-lab/` passed **双指放大** (`pinchpx`, measured **`2.83×`**), **双指缩小** (`pinchpx`, measured **`0.35×`**), **双指滑动** (`twoswipepx`), and single-finger **长按排序** regression (`B, C, A`) over both Serial and LAN `WiFiTcpControl` (`11.6–14.3 ms` command RTT, `releaseall` `5.7 ms`, mid-pinch `cancel` `10.1 ms`). LAN `WiFiHttpControl` verified `v=1.0.0` UDP discovery, `POST /px/.../pinch/...` (`40.5 ms` async / `685.3 ms` `?sync=1`), `POST /px/.../twoswipe/...` (`641.1 ms` `?sync=1`), concurrent `409 Touch busy`, mid-pinch `POST /cancel` (`45.3 ms`), and invalid-span `400`.

## HID report

The two-finger parallel Digitizers / Touch Screen descriptor uses **Report ID 1** for input and **Report ID 2** for the `Contact Count Maximum` (`0x55`) Feature Report:

- **Input Report (ID 1, 13 bytes — fits inside the default 20-byte ATT Notify payload)**:
  - Bytes `0..5`: Finger slot 0 (`Tip Switch` 1b + 7b padding, `Contact Identifier` 8b, little-endian `X` 16b `0..32767`, little-endian `Y` 16b `0..32767`).
  - Bytes `6..11`: Finger slot 1 (same 6-byte layout).
  - Byte `12`: `Contact Count` (`1` for single-finger frames, `2` for two-finger frames).
- **Feature Report (ID 2, 1 byte, GATT Report Reference Type `0x03`)**: returns `Contact Count Maximum = 2` so Linux/Android `hid-multitouch` allocates two independent multi-touch slots (`ABS_MT_SLOT 0..1`).
- **Reserved Output byte (ID 1, 1 byte)**: avoids an AmebaD 3.1.7 zero-length allocation during HID service setup.

A single-finger lift clears `Tip Switch` on slot 0 with `Contact Count = 1`; a simultaneous two-finger lift clears both `Tip Switch` bits with `Contact Count = 2`. GATT carries the report ID via the Report Reference descriptor (`0x2908`).

## Regression tests

The [host tests](tests/README.md) exercise disconnect/reconnect handling, timed waypoint paths, BLE security/readiness/bond/lifecycle state, easing curves and non-blocking `update()`/`cancel()`, and two-finger multi-touch HID descriptors, contact packing, `pinch()`, and `twoFingerSwipe()`. GitHub Actions CI runs `arduino-lint --compliance strict --library-manager submit`, CMake/CTest host tests, Chrome CDP gesture-lab checks, and `arduino-cli` compilation across both AmebaD 3.1.7 and 3.2.0-early.

## License

[MIT](LICENSE).
