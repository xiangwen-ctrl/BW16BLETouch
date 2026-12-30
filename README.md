# BW16BLETouch

English · [简体中文](README_zh.md)

Use an Ai-Thinker BW16 (RTL8720DN / AmebaD) as a single-finger Bluetooth LE HID touchscreen for Android. Send taps, double taps, holds, and drags from an Arduino sketch using either absolute HID coordinates or pixels from a full-screen screenshot.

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
2. Download `BW16BLETouch-0.5.0.zip` from the [release page](https://github.com/xiangwen-ctrl/BW16BLETouch/releases/tag/v0.5.0). In Arduino IDE choose **Sketch → Include Library → Add .ZIP Library**. For manual installation, put the repository under the sketchbook's `libraries/BW16BLETouch` directory with `library.properties` directly inside.
3. Upload the sketch and reset the board. Pair **BW16 Touch** in Android's Bluetooth settings. Open a drawing or touch-test app.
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

`longPressDrag()` takes start/end coordinates, then `holdMs=800`, `durationMs=400`, `steps=20`, and optional `Units`. `longPressDragPixel()` takes the same arguments with pixel coordinates. A zero hold is allowed.

`swipePath(points, count, stepsPerSegment=20, units=Units::Hid)` and `swipePathPixel(points, count, stepsPerSegment=20)` keep one contact down for the entire route. Each `PathPoint` contains signed 32-bit X/Y and unsigned 16-bit `travelMs`/`holdMs`. The first travel time must be zero; every later travel time must be at least `stepsPerSegment`, which must be positive. At least two points are required. Holds can be zero, including the first and last holds. The example holds initially, moves to the next point, pauses there, reverses direction and finally releases.

The entire route is validated before pressing. Keep the array valid and unchanged until the call returns. Movement is linear between points, with the same step count on each segment. Calls block through travel and holds. A disconnect aborts the remaining route; a new connection requires a new gesture.

## API reference

All instances share the board's BLE peripheral, HID service and contact state. Make calls sequentially from one task. The gesture methods block the caller until the final report has been submitted or a disconnect has been detected.

| Method | Behavior |
| --- | --- |
| `begin(name, manufacturer)` | Starts the peripheral. Defaults to `"BW16 Touch"` and `"BW16BLETouch"`. Name and manufacturer accept 1–18 and 1–20 UTF-8 bytes respectively. Invalid arguments or a second call while running return false. |
| `isConnected()` | Reports BLE link state on peripheral connection slot 0. Allow time after pairing for Android to discover HID and subscribe, or poll `isReady()`. A stack disconnect invalidates the active contact even when the sketch makes no calls while offline. After reconnection, start a fresh press. |
| `isAuthenticated()` | Reports whether the active BLE link is encrypted (`sec_level != GAP_SEC_LEVEL_NO`). Because this peripheral uses Just Works pairing (no I/O capability), an encrypted Just Works or LE Secure Connections link returns true without MITM verification. |
| `isReady()` | Reports whether the link is encrypted and the host has enabled notifications on the HID touch input report (either live CCCD subscription or restored bonded CCCD). After remaining ready for 600 ms, automatically requests a 7.5–15 ms low-latency connection interval (up to 3 attempts spaced 1 s apart while the interval exceeds 15 ms, unless overridden by `requestConnInterval()`). |
| `connIntervalMs()` | Returns the active BLE connection interval in milliseconds (1.25 ms steps, e.g. `7.5`, `11.25`, `15.0`), or `0.0` when disconnected. |
| `requestConnInterval(minMs=7.5, maxMs=15.0, latency=0, timeoutMs=4000)` | Sends a BLE connection parameter update request (`7.5`–`4000.0` ms, `latency` 0–499, `timeoutMs` 100–32000 satisfying `timeoutMs > (1 + latency) * maxMs * 2`). The Android host makes the final decision; poll `connIntervalMs()` to observe the accepted value. |
| `setBatteryLevel(level)` | Sets the Battery Service level percentage (`0`–`100`, initialized to `100` in `begin()`). May be called before or after `begin()`. |
| `bondCount()` | Returns the number of bonded hosts stored in flash while BLE is running (0 before `begin()` or after `end()`). |
| `clearBonds()` | Releases any active contact, disconnects the active link, and erases all stored BLE bond keys. Requires BLE to be running. |
| `end()` | Releases an active contact if possible, disconnects and shuts down BLE. Resolution and rotation persist in RAM. |
| `setScreenResolution(w,h)` | Sets the current screenshot width and height, each from 1 to 32768. Required for pixel methods after a board reset. |
| `setRotation(degrees)` | Accepts 0 (default), 90, 180 or 270. Both mapping setters reject changes during an active press. |
| `press(x,y)`, `moveTo(x,y)`, `release()` | Starts a contact, moves it, then lifts at its last reported position. A move or release requires an active contact. |
| `tap(x,y,holdMs=60)` | Press, hold for the specified time, then release. |
| `doubleTap(x,y,intervalMs=120)` | Two 60 ms taps. The interval runs from the first release to the second press. |
| `longPress(x,y,holdMs=800)` | Holds for the requested duration. Android and the target app determine the long-press threshold. |
| `longPressDrag(x1,y1,x2,y2,holdMs=800,durationMs=400,steps=20)` | Holds at the start, moves continuously, then releases. |
| `swipePath(points,count,stepsPerSegment=20)` | Validates and follows all waypoints with per-point travel and holds; one press and one release. |
| `swipe(x1,y1,x2,y2,durationMs=400,steps=20)` | Validates both endpoints, presses, moves in linear steps and releases. Requires 1 ≤ steps ≤ durationMs. Start with 15–30 ms per step. |

Coordinates default to `BW16BLETouch::Units::Hid`. Each method taking coordinates also accepts a final `Units::Pixels` argument (use `using Units = BW16BLETouch::Units;`). The equivalent pixel shortcuts are `pressPixel`, `moveToPixel`, `tapPixel`, `doubleTapPixel`, `longPressPixel`, `swipePixel`, `longPressDragPixel` and `swipePathPixel`. They use the same timing defaults; `release()` works with either coordinate system.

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
- [SerialCommand](examples/SerialCommand/SerialCommand.ino) accepts one command per line at 115200 baud. Try `status`, `info`, `size 1080 2400`, then `pixel 540 1200`. Other commands are `clearbonds`, `interval MIN MAX`, `rotation DEG`, `tap X Y`, `longpress X Y MS` and `swipe X1 Y1 X2 Y2 MS STEPS`. Only `pixel` takes pixel coordinates.
- [WiFiHttpControl](examples/WiFiHttpControl/WiFiHttpControl.ino) connects to a 2.4 or 5 GHz network using the SSID and password you enter in the sketch. Open the IP printed on Serial Monitor, select a gesture and choose HID or screen pixels. The board sends the gesture to the Android host over BLE.

### Local HTTP interface

`GET /` serves the form. Send a `POST` with an empty body to any path below. All path arguments are unsigned decimal integers. Replace the example IP with the board's IP.

| Gesture | HID path | Pixel path |
| --- | --- | --- |
| Tap | `/tap/X/Y` | `/px/W/H/tap/X/Y` |
| Long press | `/longpress/X/Y/MS` | `/px/W/H/longpress/X/Y/MS` |
| Swipe | `/swipe/X1/Y1/X2/Y2/MS/STEPS` | `/px/W/H/swipe/X1/Y1/X2/Y2/MS/STEPS` |

```sh
curl -X POST http://192.168.1.50/px/1080/2400/tap/540/1200
curl -X POST http://192.168.1.50/px/1080/2400/longpress/270/840/800
curl -X POST http://192.168.1.50/px/1080/2400/swipe/180/1600/900/1600/600/30
```

Each pixel request supplies its own W and H. MS is 1–65535. The client timeout should exceed the gesture duration. HTTP 200 indicates submission, 400 invalid parameters, 404 an unknown route, and 409 an unavailable touch device. The example uses unauthenticated HTTP on a trusted LAN.

## Gesture acceptance page

Open [tools/gesture-lab/index.html](tools/gesture-lab/index.html) in the Android browser, or serve it on your LAN. The [tool instructions](tools/gesture-lab/README.md) cover screen coordinate calibration, pass/fail thresholds and automated browser checks. The page checks long-press reordering, a continuous polyline, and a hold followed by a path with a stop and reversal. Exported JSON includes pointer IDs, event timestamps, screen coordinates and verdicts.

## Troubleshooting

- **Connected but no touches.** Enable the input-device option if Android offers it, allow HID discovery to complete, and use Android's **Pointer location** or a drawing app to check events on the active display.
- **Old HID profile after reflashing.** Forget the board in Bluetooth settings, reset it and pair again. If needed, toggle Bluetooth. Clearing system Bluetooth storage on devices that allow it can also remove other pairings.
- **Offset or rotated touches.** Recheck the full screenshot dimensions, restore rotation 0, and test the three points above.
- **Upload or serial trouble.** Close terminals holding the USB port. For manual download mode, hold BURN, press and release RST, then release BURN. Reset after uploading. Select 115200 baud and a newline for the serial example.

## Tested compatibility

| Board and core | Android host | Hardware checks |
| --- | --- | --- |
| Ai-Thinker BW16-Kit, AmebaD 3.1.7 | Xiaomi Pad 6 Pro, 1800 × 2880 portrait | Pixel taps, holds and swipes over serial; all three gestures from a browser and direct HTTP requests on a 5 GHz LAN; `longPressDragPixel()` and `swipePathPixel()` acceptance routes. |
| Ai-Thinker BW16-Kit, AmebaD 3.2.0-build20260109 | Xiaomi Pad 6 Pro (Android 15), 1800 × 2880 portrait | LE Secure Connections (`GAP_SEC_LEVEL_SC_UNAUTHEN`), `isReady()` CCCD detection, automatic 15.00 ms / manual 11.25 ms connection interval negotiation, `bondCount()` / `clearBonds()`, 10/10 rapid `end()` → `begin()` lifecycle cycles, and 10/10 automatic reconnection on both cold reboot and `end()` → `begin()`. |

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

## HID report

The single-finger Digitizers / Touch Screen descriptor uses report ID 1. Each input report has seven bytes: tip switch, contact ID, little-endian X, little-endian Y, and contact count. A lift clears the tip switch and still describes one contact record. GATT carries the report ID separately. One reserved output byte avoids an SDK 3.1.7 zero-length allocation during setup. Two-finger pinch would require a different descriptor.

## Regression tests

The [host tests](tests/README.md) exercise disconnect and reconnect between sketch calls, interrupted gestures, complete-path validation, timing and pixel mapping.

## License

[MIT](LICENSE).
