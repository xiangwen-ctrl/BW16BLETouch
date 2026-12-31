# Changelog

All notable changes to **BW16BLETouch** are documented in this file.

The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-30

### Upgrade Note (Breaking HID Schema Change)
- The BLE HID Report Map has been upgraded from a 1-finger (7-byte) descriptor to a **2-finger parallel multi-touch** descriptor (13-byte Input Report ID 1 + 1-byte Feature Report ID 2 `Contact Count Maximum = 2`).
- **Previously paired Android hosts must forget and re-pair the BW16 once** after upgrading from v0.x so Android refreshes its cached GATT/HID service table.
- All v0.4.0–v0.6.0 C++ APIs remain 100% source-compatible.

### Added
- **Two-finger parallel BLE HID multi-touch**:
  - 13-byte parallel Input Report (2 × 6-byte Finger logical collections + 1-byte `Contact Count` `0..2`) fitting within the default 20-byte ATT Notify payload.
  - GATT Feature Report characteristic (`0x2A4D`, Report Reference ID `2`, Type `0x03`) exposing `Contact Count Maximum = 2` for standard Linux/Android `hid-multitouch` multi-slot recognition.
- **Two-finger public APIs** (with `*Pixel` shortcuts and full `Easing` + rotation support):
  - Blocking: `pinch()`, `twoFingerSwipe()`, `pinchPixel()`, `twoFingerSwipePixel()`.
  - Non-blocking: `startPinch()`, `startTwoFingerSwipe()`, `startPinchPixel()`, `startTwoFingerSwipePixel()`, integrated into `update()` / `cancel()` / `isBusy()` with simultaneous two-finger release.
  - Low-level per-finger contact primitives: `maxContacts` (`2`), `pressFinger()`, `moveFinger()`, `releaseFinger()`, `releaseAll()`, `pressFingerPixel()`, `moveFingerPixel()`.
- **Examples**:
  - New `examples/MultiTouch/MultiTouch.ino` demonstrating zoom-in/out pinch, two-finger parallel swipe, manual two-finger contacts, and mid-flight cancellation.
  - Added `pinch` / `pinchpx` / `twoswipe` / `twoswipepx` commands to `SerialCommand` and `WiFiTcpControl` (plus `releaseall`), and `POST /pinch/...` / `POST /twoswipe/...` (and `/px/W/H/...`) routes to `WiFiHttpControl`.
- **Gesture acceptance lab (`tools/gesture-lab/`)**:
  - Added `双指放大` (`pinch`), `双指缩小` (`pinchin`), and `双指滑动` (`twoswipe`) interactive tasks with live dual-finger traces, scale readout, and ready-to-use pixel calibration coordinates.
  - Expanded Chrome CDP regression suite in `verify.py` from 105 to **228 cases** across three viewports (including exact `249/250/251 ms` arrival/release sync boundaries, swapped finger ordering, sparse teleport, corridor deviation, converge/diverge tolerances, mid-pinch resize, repeated cancel/recovery loops, and per-pointer JSON validation).
- **Tests & documentation**:
  - Added `tests/multitouch.cpp` covering the 2-finger descriptor, Feature Report, dense contact packing, pinch/two-finger swipe trajectories, easing, rotation, cancellation, and disconnect safety.
  - Added `CHANGELOG.md` and Mermaid architecture/lifecycle diagrams in `README.md` and `README_zh.md`.

## [0.6.0] - 2026-12-30

### Added
- **Easing curves**: `BW16BLETouch::Easing` (`Linear`, `EaseInOut`, `EaseIn`, `EaseOut`) supported on `swipe`, `longPressDrag`, `swipePath`, and their `*Pixel` / `start*` variants.
- **Zero-heap non-blocking gesture engine**: `startTap`, `startDoubleTap`, `startLongPress`, `startSwipe`, `startLongPressDrag`, `startSwipePath` (with `*Pixel` shortcuts), `update()`, `cancel()`, `isBusy()`, and `maxAsyncPathPoints = 16`.
- **Upgraded `WiFiHttpControl`**: `FlashMemory` Wi-Fi credential persistence (no hardcoded SSID/password), SoftAP (`BW16-Touch-Setup`, `http://192.168.1.1`) + Serial provisioning, 10 s Station auto-reconnect, mDNS (`_http._tcp` / `_bw16touch._tcp`), UDP `4210` LAN discovery, non-blocking `lwip_select` loop, `GET /status`, `POST /cancel`, optional easing segments, and `?sync=1`.
- **New `WiFiTcpControl` example**: Low-latency persistent TCP line protocol on port `4211` (`TCP_NODELAY`, `SO_KEEPALIVE`) sharing `FlashMemory` Wi-Fi config, mDNS, and UDP discovery.
- **Tests**: Added `tests/async_easing.cpp`.

### Fixed
- Cached bonded CCCD lookups per connection epoch to eliminate FreeRTOS SysTick slowdown caused by repeated FTL flash scans during 1 kHz `update()` polling.

## [0.5.0] - 2026-12-29

### Added
- **BLE link diagnostics & tuning**: `isAuthenticated()`, `isReady()`, `connIntervalMs()`, `requestConnInterval()`, `setBatteryLevel()`, `bondCount()`, `clearBonds()`.
- **Automatic low-latency negotiation**: Automatically requests a `7.5–15.0 ms` connection interval 600 ms after `isReady()` settles (with retry backoff and user override support).
- **Android auto-reconnect**: Switched to `GAP_ADTYPE_FLAGS_GENERAL | BREDR_NOT_SUPPORTED`, 20–40 ms undirected advertising (`ADV_IND`), LE Secure Connections (`GAP_AUTHEN_BIT_SC_FLAG`), peripheral security request, and HID Info `0x03` (`RemoteWake | NormallyConnectable`), improving automatic reconnection on Android 15 from 0/10 to 10/10.
- **CI & tests**: Added `.github/workflows/ci.yml` (`arduino-lint`, CMake host tests, Chrome CDP gesture-lab verification, AmebaD 3.1.7 & 3.2.0-early compilation) and `tests/ble_state.cpp`.

## [0.4.0] - 2026-11-15

### Added
- Timed waypoint paths (`PathPoint`, `swipePath`, `swipePathPixel`) and hold-before-drag (`longPressDrag`, `longPressDragPixel`).
- `AdvancedGestures` example, `tests/paths.cpp`, and `tools/gesture-lab/` browser acceptance page + Chrome CDP verifier.

## [0.3.1] - 2026-11-14

### Fixed
- Invalidated active touch contacts on BLE disconnect via a stack disconnect observer registered after BLE startup, plus `tests/reconnect.cpp`.

## [0.3.0] - 2026-11-13

### Added
- Pixel coordinate shortcuts (`*Pixel` methods) and bilingual `README.md` / `README_zh.md`.

## [0.2.0] - 2026-11-13

### Added
- Initial AmebaD release of `BW16BLETouch` with single-finger absolute BLE HID touch (`press`, `moveTo`, `release`, `tap`, `doubleTap`, `longPress`, `swipe`), screen resolution/rotation mapping, `BasicTouch`, `SerialCommand`, and `WiFiHttpControl`.
