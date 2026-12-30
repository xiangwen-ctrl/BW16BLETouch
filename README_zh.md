# BW16BLETouch

[English](README.md) · 简体中文 · [更新日志](CHANGELOG.md)

让 Ai-Thinker BW16（RTL8720DN / AmebaD）作为**单指与双指多点触控 BLE HID 触摸屏**，向 Android 发送绝对坐标触控。草图可以按 HID 逻辑坐标或截图像素执行阻塞或非阻塞的点击、双击、长按、滑动、路径拖拽、双指缩放与双指平行滑动。库使用板卡包内置的 AmebaBLE，坐标原点在左上角。

## 架构概览

```mermaid
flowchart LR
    A["Arduino 草图<br/>BasicTouch / MultiTouch<br/>Serial / HTTP / TCP"] --> B["BW16BLETouch 核心<br/>坐标与旋转映射<br/>零堆异步缓动引擎"]
    B --> C["AmebaD BLE HOGP<br/>13B 双指输入报告 (ID 1)<br/>Feature 最大触点=2 (ID 2)"]
    C -->|"BLE 5.0 LE SC<br/>7.5–15 ms 间隔"| D["Android 主机<br/>Linux hid-multitouch<br/>ABS_MT_SLOT 0..1"]
```

## 在自己的草图中点击屏幕中心

```cpp
#include <BW16BLETouch.h>

BW16BLETouch touch;

void setup() {
    Serial.begin(115200);
    touch.begin("BW16 Touch", "My Device");
}

void loop() {
    // 在串口监视器发送 t，触发一次中心点击。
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

1. 在 Arduino IDE 安装 Realtek **AmebaD 3.1.7**（或 **3.2.0**）板卡包，并选择 **Ai-Thinker BW16 (RTL8720DN)**。首次配置可参考 [Realtek BW16 安装指南](https://ameba-doc-arduino-sdk.readthedocs-hosted.com/en/latest/ameba_d/bw16-typeb/Getting_Started/Getting%20Started%20with%20BW16.html)。
2. 从 [v1.0.0 发布页](https://github.com/xiangwen-ctrl/BW16BLETouch/releases/tag/v1.0.0) 下载 `BW16BLETouch-1.0.0.zip`（收录后也可直接在 Arduino Library Manager 搜索安装），选择「项目 → 加载库 → 添加 .ZIP 库」。手动安装时，将仓库目录放到草图簿的 `libraries/BW16BLETouch` 下，确保目录内直接包含 `library.properties`。
3. 新建草图，粘贴以上代码，选择 BW16 的 USB 串口并上传。按 RST 后，在 Android 系统蓝牙设置中配对 **BW16 Touch**（从 v0.x 升级至 v1.0.0 请先**取消旧配对并重新配对一次**，使 Android 刷新新的双指 HID Report Map）。
4. 打开绘图或触点测试页面，将 Arduino 串口监视器设为 **115200**，发送字母 `t`。屏幕中心应收到一次点击。自己的按钮或定时器可以直接调用同一个 `touch.tap()`。

### 用截图像素执行手势

例如当前方向的完整截图是 1080 × 2400，在 `setup()` 中设置尺寸：

```cpp
touch.setScreenResolution(1080, 2400);
```

在自己的事件处理函数中任选一种调用。以下坐标均按该截图计算：

```cpp
touch.tapPixel(540, 1200);                                  // 点击中心
touch.longPressPixel(270, 840, 800);              // 按住 800 ms
touch.swipePixel(180, 1600, 900, 1600, 600, 30);  // 向右滑动
```

### 长按拖动与路径滑动

```cpp
touch.longPressDragPixel(540, 900, 540, 1500, 850, 900, 45);

const BW16BLETouch::PathPoint route[] = {
    // X、Y、从前一点移来的时长、到达后的停留时长，时间单位为 ms
    {180, 1500,   0, 850},
    {820, 1450, 900, 600},
    {350,  900, 900,   0},
    {900,  850, 900,   0}
};
touch.swipePathPixel(route, sizeof(route) / sizeof(route[0]), 45);
```

`longPressDrag()` 依次接受起终点坐标、`holdMs=800`、`durationMs=400`、`steps=20`、可选 `Units` 和可选 `Easing`（默认 `Linear`，可选 `EaseInOut`、`EaseIn`、`EaseOut`）。`longPressDragPixel()` 的坐标使用像素。初始停留可以为零。

`swipePath(points, count, stepsPerSegment=20, units=Units::Hid, easing=Easing::Linear)` 和 `swipePathPixel(points, count, stepsPerSegment=20, easing=Easing::Linear)` 全程只保持一个触点。`PathPoint` 的 X/Y 为有符号 32 位整数，`travelMs` 和 `holdMs` 为无符号 16 位整数。第一个点的 travelMs 必须为零，后续各点的 travelMs 必须至少等于正数 stepsPerSegment。路径至少两个点，每个点的 holdMs 都可以为零，包括起点和终点。上例在起点长按，向下一点移动并停靠，再折返、到终点抬起。

整条路径在按下前完成校验。阻塞调用 `swipePath()` 返回前，数组需始终有效且保持原值。每段按相同的步数和所选 `Easing` 曲线插值（默认线性）；任何阶段断线都会终止后续路径，新连接需发起新手势。

### 非阻塞手势与缓动曲线

当草图同时处理 Wi-Fi 套接字、串口指令，或需要在滑动中途取消手势时，可使用 `start*` 系列非阻塞接口，并在 `loop()` 中持续调用 `touch.update()` 推进：

```cpp
void loop() {
    touch.update(); // 推进当前非阻塞手势并维护 BLE 链路状态
    // ... 无阻塞处理 Wi-Fi、按键或串口指令 ...
}

// 发起 S 型缓动滑动，并在需要时中途立即取消：
touch.startSwipePixel(180, 1600, 900, 1600, 600, 30, BW16BLETouch::Easing::EaseInOut);
if (shouldStop && touch.isBusy()) {
    touch.cancel(); // 立即在当前位置抬手并清理手势状态
}
```

`startSwipePath()` 会将最多 `BW16BLETouch::maxAsyncPathPoints`（`16`）个映射后的路标点拷贝至静态内部缓冲区（零堆分配），调用返回后无需继续保持外部数组存活；阻塞版 `swipePath()` 仍保持无路标点数上限。

### 双指多点触控（缩放与双指滑动）

```cpp
// 以 1080 × 2400 截图坐标为例，围绕中心 (540, 1200) 放大与缩小：
touch.pinchPixel(540, 1200, 220, 760, 500, 25, BW16BLETouch::Easing::EaseInOut);
touch.pinchPixel(540, 1200, 760, 220, 500, 25, BW16BLETouch::Easing::EaseInOut);

// 双指平行上滑（双指间距 240 px）：
touch.twoFingerSwipePixel(540, 1650, 540, 750, 240, 500, 25, BW16BLETouch::Easing::EaseInOut);

// 非阻塞版本（由 loop() 中 touch.update() 推进，可随时 touch.cancel() 同时抬起双指）：
touch.startPinchPixel(540, 1200, 220, 760, 500, 25, BW16BLETouch::Easing::EaseInOut);
touch.startTwoFingerSwipePixel(540, 1650, 540, 750, 240, 500, 25);

// 底层分指原语（fingerId 取 0 或 1），用于自定义斜角、旋转或错峰多指轨迹：
touch.pressFingerPixel(0, 420, 1200);
touch.pressFingerPixel(1, 660, 1200);
touch.moveFingerPixel(0, 320, 1100);
touch.moveFingerPixel(1, 760, 1300);
touch.releaseAll(); // 在同一帧 HID 报告中同时抬起两指
```

`pinch()` 围绕 `(centerX, centerY)` 水平对称放置两指：`startSpan < endSpan` 为双指外扩放大，`startSpan > endSpan` 为双指捏合缩小。`twoFingerSwipe()` 按滑动方向的垂直方向对称排布两指（竖滑时水平排布、横滑时垂直排布、斜滑时正交排布）。按下前会先完成全部四个起终点坐标的越界与旋转校验；执行中调用 `cancel()`、`end()` 或 `clearBonds()` 会在单帧内同时抬起两指。

## API 参考

库使用 AmebaD 的全局 BLE 外设和 HID 服务。所有实例共享一套状态，在同一个任务中顺序调用，勿与另一个直接管理 `BLE` 的外设库并用。阻塞式手势会等待直到提交抬起帧或检测到断连；非阻塞式 `start*` 手势共用同一状态机，由 `update()` 驱动。

| 调用 | 参数与行为 |
| --- | --- |
| `begin(deviceName, manufacturer)` | 两项可省略，默认分别为 `BW16 Touch` 和 `BW16BLETouch`。名称限 1–18 个 UTF-8 字节以容纳广播，制造商限 1–20 字节。启动中重复调用或参数无效返回 false。 |
| `isConnected()` | 返回外设连接槽 0 的 BLE 链路状态。首次配对需等待 Android 完成 HID 发现和通知订阅，或直接轮询 `isReady()`。 |
| `isAuthenticated()` | 返回当前 BLE 链路是否已完成加密（`sec_level != GAP_SEC_LEVEL_NO`）。本库采用无 I/O 的 Just Works 配对，因此加密后的 Just Works / LE Secure Connections 链路即返回 true（不含 MITM 校验）。 |
| `isReady()` | 返回链路是否已加密且主机已开启 HID 触控输入报告通知（实时 CCCD 订阅或按连接 epoch 缓存的已绑定 CCCD）。就绪满 600 ms 后若连接间隔仍高于 15 ms，会自动发起 7.5–15 ms 低延迟协商（最多重试 3 次、间隔 1 s；若用户显式调用过 `requestConnInterval()` 则不再自动覆盖）。 |
| `connIntervalMs()` | 返回当前 BLE 连接间隔（单位毫秒，1.25 ms 步进，如 `7.5`、`11.25`、`15.0`）；未连接时返回 `0.0`。 |
| `requestConnInterval(minMs=7.5, maxMs=15.0, latency=0, timeoutMs=4000)` | 主动向主机发起连接参数更新请求（范围 `7.5`–`4000.0` ms、`latency` 0–499、`timeoutMs` 100–32000 且满足 `timeoutMs > (1 + latency) * maxMs * 2`）。最终参数由 Android 主机决定，可通过 `connIntervalMs()` 查询实际生效值。 |
| `setBatteryLevel(level)` | 设置电量服务的百分比（`0`–`100`，`begin()` 默认初始化为 `100`）；可在 `begin()` 前后调用。 |
| `bondCount()` | 返回 Flash 中当前已保存的 BLE 绑定设备数量（未启动或 `end()` 后返回 0）。 |
| `clearBonds()` | 若存在活跃触点则先抬起，清理异步手势状态，断开当前连接并清除全部 BLE 绑定密钥。需在 BLE 运行中调用。 |
| `end()` | 尝试抬起有效触点、清理异步手势状态、断开连接并关闭 BLE 外设。可再次 begin。当前运行期内保留尺寸和旋转设置。 |
| `setScreenResolution(w, h)`、`setRotation(degrees)` | 配置坐标映射。角度仅接受 0、90、180、270；使用 uint16_t 容纳 270。按下期间或异步手势执行期间拒绝改变映射。 |
| `press(x, y, units)`、`moveTo(x, y, units)`、`release()` | 控制 0 号触点的按下、移动与抬起。`isBusy()` 为真时返回 false。 |
| `pressFinger(id, x, y, units)`、`moveFinger(id, x, y, units)`、`releaseFinger(id)`、`releaseAll()` | 底层分指触控原语（`id` 为 `0` 或 `1`，受 `maxContacts` 约束）。按需紧凑打包为 1 或 2 触点并行帧；`releaseAll()` 在同一帧内同时抬起所有活跃触点。 |
| `tap(x, y, holdMs, units)` | 按下后等待并抬起。holdMs 默认 60。 |
| `doubleTap(x, y, intervalMs, units)` | 两次各按住 60 ms 的点击。intervalMs 从首次抬起算到第二次按下，默认 120。 |
| `longPress(x, y, holdMs, units)` | 默认按住 800 ms。长按阈值由 Android 和应用决定。 |
| `swipe(x1, y1, x2, y2, durationMs, steps, units, easing)` | 按下、按所选 `Easing`（`Linear` / `EaseInOut` / `EaseIn` / `EaseOut`）插值移动到终点、抬起。默认 400 ms、20 步、线性。两个端点均在按下前校验，要求 1 ≤ steps ≤ durationMs。 |
| `pinch(cx, cy, startSpan, endSpan, durationMs, steps, units, easing)` | 校验全部四个起终点后双指同时按下，围绕 `(cx, cy)` 水平对称按 `Easing` 插值缩放，结束后同时抬起。 |
| `twoFingerSwipe(x1, y1, x2, y2, fingerSpan, durationMs, steps, units, easing)` | 按垂直于滑动方向排布间距为 `fingerSpan` 的双指，同步插值平行滑动后同时抬起。 |
| `startTap`、`startDoubleTap`、`startLongPress`、`startSwipe`、`startLongPressDrag`、`startSwipePath`、`startPinch`、`startTwoFingerSwipe` | 所有单指与双指定时手势的非阻塞版本（均提供 `*Pixel` 简写）。完成校验并发送首帧按下后立即返回，由 `update()` 推进。 |
| `update()` | 推进当前非阻塞手势并执行 BLE 链路维护。手势仍在进行时返回 `true`，空闲或完成后返回 `false`。 |
| `cancel()` | 立即取消正在执行的非阻塞手势，若当前处于按下状态则在最后坐标发送抬手帧（双指手势同时抬起两指）。确实取消了手势返回 `true`，空闲返回 `false`。 |
| `isBusy()` | 当前活动 BLE 链路上是否有非阻塞手势正在执行。 |

所有带 `units` 的方法默认使用 `Units::Hid`，缓动曲线默认 `Easing::Linear`，显式传入 `Units::Pixels` 可使用像素坐标。另有 `pressPixel`、`moveToPixel`、`pressFingerPixel`、`moveFingerPixel`、`tapPixel`、`doubleTapPixel`、`longPressPixel`、`swipePixel`、`longPressDragPixel`、`swipePathPixel`、`pinchPixel`、`twoFingerSwipePixel` 以及对应的 `startTapPixel`、`startDoubleTapPixel`、`startLongPressPixel`、`startSwipePixel`、`startLongPressDragPixel`、`startSwipePathPixel`、`startPinchPixel`、`startTwoFingerSwipePixel` 简写。


手势的时长、间隔和步数参数为 uint16_t。建议先按每 15–30 ms 一步调试滑动。成功返回 true 表示调用已向本地 BLE 栈提交所需报告。AmebaBLE 的 `inputReport()` 返回 void，无法提供主机接收确认。断连、坐标越界、未配置像素尺寸或触点状态不匹配时返回 false。分步拖拽中若移动参数有误，仍可在最后有效位置调用 `release()`。库会根据蓝牙栈的断连通知让旧触点失效，即使草图在离线期间没有调用库。重连后请重新按下。

## 选择坐标系

**逻辑坐标**的两个轴独立取整数 `0..32767`，适合跨分辨率操作。`(0, 0)` 位于左上角，X 向右，Y 向下。横纵各取 16384 约为屏幕中心。

**像素坐标**取自当前方向的完整截图。先调用 `setScreenResolution(W, H)`，合法范围为 `0 ≤ x < W`、`0 ≤ y < H`。每个轴使用整数公式 `floor((2 * pixel + 1) * 16384 / extent)` 将点击定位到像素区间的中心。宽高支持 1 到 32768。初始像素尺寸未设置，复位后需重新设置。建议用原始截图读取坐标，裁剪图需要补回裁剪偏移，缩放图需要先换算到原图尺寸。

**旋转校准**。先用默认 `0` 测试；若 Android 已代为处理旋转，直接使用当前截图宽高即可。如果方向不符，再设置当前截图相对原生 HID 方向的顺时针角度。每次旋转后把宽高更新为新截图的实际宽高。下表中的 `u, v` 是按当前截图换算出的逻辑坐标，`M = 32767`。

| 设置 | 发给 HID 的 X、Y |
| --- | --- |
| 0 | u, v |
| 90 | v, M − u |
| 180 | M − u, M − v |
| 270 | M − v, u |

例如原生竖屏为 1080 × 2400，画面顺时针转成 2400 × 1080，且需要固件补偿，则依次调用 `setScreenResolution(2400, 1080)` 和 `setRotation(90)`。建议在目标 Android 上用中心、宽 20% 高 40%、宽 80% 高 30% 三点检验方向和范围。单测中心无法识别旋转。

## 通用示例

在 Arduino IDE 的「文件 → 示例 → BW16BLETouch」中打开以下草图。

### [BasicTouch](examples/BasicTouch/BasicTouch.ino)

在配对前打开测试页面。每次检测到新连接，示例等待 2 秒，然后演示中心点击、左上长按、底部从左向右滑动；同一连接只演示一次。

### [AdvancedGestures](examples/AdvancedGestures/AdvancedGestures.ino)

演示长按拖动、折线路径，以及带起点长按和中途停靠的路径。按目标截图修改示例宽高和通用坐标，串口发送 `d`、`p` 或 `h` 触发。

### [MultiTouch](examples/MultiTouch/MultiTouch.ino)

演示非阻塞双指放大（`i`）、双指缩小（`o`）、双指平行上/下滑（`u` / `d`）、手动分指控制（`m`）以及中途取消（`c`），串口发送对应单字母即可触发。

### [SerialCommand](examples/SerialCommand/SerialCommand.ino)

串口监视器设为 115200 波特率，行尾选择「换行」。每行一条命令，内部通过 `touch.update()` 非阻塞推进手势，支持中途发送 `cancel` 取消。`pixel`、`pinchpx`、`twoswipepx` 使用当前截图坐标，`tap`、`longpress`、`swipe`、`pinch`、`twoswipe` 使用 HID 逻辑坐标。以下各行可以单独发送。

```text
status
info
cancel
interval 8 15
clearbonds
size 1080 2400
rotation 0
pixel 540 1200
tap 16384 16384
longpress 8192 8192 800
swipe 4096 24576 28672 24576 600 30 easeinout
pinchpx 540 1200 220 760 500 25 easeinout
twoswipepx 540 1650 540 750 240 500 25 easeinout
```

### [WiFiHttpControl](examples/WiFiHttpControl/WiFiHttpControl.ino)

无需在源码中硬编码 Wi-Fi 密码：凭据通过 `FlashMemory` 持久化保存（同时兼容 AmebaD 3.1.7 与 3.2.0，且与 BLE FTL 绑定分区物理隔离）。首次上电（无配置）自动开启开放配网热点 `BW16-Touch-Setup`（访问 `http://192.168.1.1` 提交 SSID/密码），串口也随时支持 `wifi <ssid> [password]`、`wifi status`、`wifi clear`、`clearbonds`。进入 Station 模式后支持断网每 10 s 自动重连、mDNS 服务广播（主机名 `Ameba_XXXXXX.local`，服务实例 `bw16-touch-XXXX`，`_http._tcp` / `_bw16touch._tcp`）以及 UDP 4210 局域网发现（发送 `BW16TOUCH_DISCOVER` 即回复设备 IP 与状态）。

`GET /` 返回控制页（SoftAP 模式下返回配网页），`GET /status` 返回 BLE/Wi-Fi JSON 状态。以下接口均使用 `POST`，参数是十进制整数，无请求体。路径不加前缀时使用 HID 逻辑坐标（0..32767）；加上 `/px/W/H` 前缀后以像素坐标执行。

| 操作 | HID 路径 | 像素路径 |
|---|---|---|
| 单击，按住 60 ms | `/tap/X/Y` | `/px/W/H/tap/X/Y` |
| 长按 | `/longpress/X/Y/MS` | `/px/W/H/longpress/X/Y/MS` |
| 滑动（可选缓动） | `/swipe/X1/Y1/X2/Y2/MS/STEPS[/{easing}]` | `/px/W/H/swipe/X1/Y1/X2/Y2/MS/STEPS[/{easing}]` |
| 双指缩放（可选缓动） | `/pinch/CX/CY/S1/S2/MS/STEPS[/{easing}]` | `/px/W/H/pinch/CX/CY/S1/S2/MS/STEPS[/{easing}]` |
| 双指滑动（可选缓动） | `/twoswipe/X1/Y1/X2/Y2/SPAN/MS/STEPS[/{easing}]` | `/px/W/H/twoswipe/X1/Y1/X2/Y2/SPAN/MS/STEPS[/{easing}]` |
| 取消当前手势 | `/cancel` | `/cancel` |

MS 为 1..65535 毫秒，滑动/缩放要求 1 ≤ STEPS ≤ MS，可选 `{easing}` 支持 `linear`（默认）、`easeinout`、`easein`、`easeout`。默认采用非阻塞启动并立即返回 HTTP 200（便于中途调用 `POST /cancel` 且避免长手势 HTTP 超时）；如需等待手势完成后再返回可在路径末尾加 `?sync=1`。参数错误返回 400，未知路由返回 404，触控繁忙或未连接返回 409。此示例使用无需登录的明文 HTTP，适合受信任的局域网。

将下面的 IP 换成串口显示的地址（或 `Ameba_XXXXXX.local`），示例使用 1080 × 2400 的完整截图。

```sh
curl -X POST http://192.168.1.50/px/1080/2400/tap/540/1200
curl -X POST http://192.168.1.50/px/1080/2400/longpress/270/840/800
curl -X POST http://192.168.1.50/px/1080/2400/swipe/180/1600/900/1600/600/30/easeinout
curl -X POST http://192.168.1.50/px/1080/2400/pinch/540/1200/220/760/500/25/easeinout
curl -X POST http://192.168.1.50/px/1080/2400/twoswipe/540/1650/540/750/240/500/25/easeinout
curl -X POST http://192.168.1.50/cancel
```

### [WiFiTcpControl](examples/WiFiTcpControl/WiFiTcpControl.ino)

面向脚本与高频控制的低延迟 TCP 长连接示例（端口 `4211`，开启 `TCP_NODELAY`），复用与 `WiFiHttpControl` 完全一致的 `FlashMemory` Wi-Fi 配置格式、断网自动重连、mDNS（`_bw16touch._tcp`）和 UDP 4210 局域网发现。支持 `ping`、`status`、`info`、`cancel`、`clearbonds`、`interval`、`size`、`rotation`、原始流式 `press`/`move`/`release`/`releaseall` 以及带缓动曲线的非阻塞 `tap`/`pixel`/`doubletap`/`longpress`/`swipe`/`drag`/`pinch`/`pinchpx`/`twoswipe`/`twoswipepx`。

## 手势验收页

在 Android 浏览器打开 [tools/gesture-lab/index.html](tools/gesture-lab/index.html)，也可通过局域网提供该页面。[工具说明](tools/gesture-lab/README.md)包含坐标校准、验收阈值和 Chrome CDP 自动化回归（3 种视口共 **228 项用例**，含 `249/250/251 ms` 双指按下/抬起同步窗口精确边界）。页面提供 6 项验收任务：长按排序、连续折线、长按折返与停靠、双指放大（比例 ≥ 1.8×）、双指缩小（比例 ≤ 0.55×）以及双指平行滑动；导出的 JSON 包含逐指触点 ID、时间、全屏坐标、缩放比例和判定。

## 设备配对与排查

- **能连接但没有触控**。在系统蓝牙设置中打开该设备的「输入设备」开关（若系统提供），等待首次配对完成。在开发者选项打开「指针位置」或「显示点按操作」，用绘图页面复测。如仅出现光标，检查 Android 对外部触摸屏的识别和当前活动显示屏。不同厂商的映射可能有差异。
- **换固件后仍沿用旧设备类型**。先在 Android 蓝牙详情中「取消配对 / 忽略设备」，复位 BW16，重新扫描并配对。必要时关闭再开启蓝牙后重试。如果依旧读到旧服务，可在该系统允许时清除系统蓝牙服务的存储后重配；此操作可能同时移除其他配对记录。
- **落点成比例偏移、横竖颠倒**。用当前方向的完整截图重设尺寸，恢复 rotation 0 后按三个测试点检查，再决定是否需要旋转补偿。应用的局部坐标需要加上它在全屏中的偏移。
- **上传失败或看不到串口回应**。确认选择 USB 串口，关闭占用端口的终端；按住 BURN，短按并松开 RST，再松开 BURN 进入下载模式。烧录后复位，以 115200 波特率和换行符发送命令。

## 实测兼容性

| 开发板与板卡包 | Android 主机 | 实测功能 |
| --- | --- | --- |
| Ai-Thinker BW16-Kit · AmebaD 3.1.7 | 小米 Pad 6 Pro，竖屏 1800 × 2880 | 串口像素单击、长按、滑动；5 GHz 局域网网页与独立 HTTP 接口各执行三种手势；`longPressDragPixel()` 与 `swipePathPixel()` 路径验收 |
| Ai-Thinker BW16-Kit · AmebaD 3.2.0-build20260109 | 小米 Pad 6 Pro（Android 15），竖屏 1800 × 2880 | LE Secure Connections（`GAP_SEC_LEVEL_SC_UNAUTHEN`）、`isReady()` CCCD 检测、自动 15.00 ms / 手动 11.25 ms 连接间隔协商、`bondCount()` / `clearBonds()`、连续 10 轮 `end()` → `begin()` 生命周期、冷重启与软重启各 10/10 自动重连、4 种缓动曲线与中途 `cancel()`、`FlashMemory` Wi-Fi 配网与 SoftAP/STA 重启共存，以及 **v1.0.0 双指多点触控**（`hid-multitouch` `ABS_MT_SLOT 0..1`、`pinch`、`twoFingerSwipe`、中途双槽 `cancel()` 与 `tools/gesture-lab/` 浏览器端到端验收） |

在这六次网络手势测试中，平板浏览器回传的起点和终点换算到屏幕像素后，单轴偏差最大为 0.5 像素。其他设备可按上方三点法校准。四个随库示例均已使用 BW16 板型编译。封装后的 longPressDragPixel()、swipePathPixel() 也已在同一设备上完成长按排序、四点折线和长按折返停靠验收。长按拖动配置起点停留 850 ms，首次移动实测约 903 ms；复合路径配置中途停留 600 ms，路标半径内停留实测约 686 ms（含半径内移动）。每项全程保持一个触点 ID，直至终点抬起。

**连接间隔与安全等级。** 在小米 Pad 6 Pro（Android 15）+ AmebaD `3.2.0-build20260109` 上，首次配对协商为 LE Secure Connections Just Works（`GAP_SEC_LEVEL_SC_UNAUTHEN`，`0x07`），初始连接间隔 30.00 ms。轮询 `isReady()` 后 10/10 轮自动协商至 **15.00 ms**；手动调用 `requestConnInterval(7.5f, 7.5f)` 可进一步降至 **11.25 ms**（该主机可接受的最低间隔）。

**手动重连（v0.4.0 / AmebaD 3.1.7）。** 平板先记录到点击 (450.49, 1400.45)。在同一次上电中，草图执行 `end()`，确认连接已断开，再执行 `begin()`。在平板上手动连接原配对后，沿用原像素尺寸的第二次点击落在 (900.49, 1400.45)。

**自动重连。** 改为 `GAP_ADTYPE_FLAGS_GENERAL | BREDR_NOT_SUPPORTED`、20–40 ms 快速无定向广播（`ADV_IND`）、LE Secure Connections（`GAP_AUTHEN_BIT_SC_FLAG`）、外设主动安全请求及 HID Info `0x03`（`RemoteWake | NormallyConnectable`）后，在 AmebaD `3.2.0-build20260109` + 小米 Pad 6 Pro（Android 15）上全程无手动蓝牙操作测得：

| 重连实验场景 | 自动重连并就绪 | 稳定连接间隔 | 实测备注 |
| --- | --- | --- | --- |
| MCU 冷重启（`sys_reset()`，10 轮） | **10 / 10**（上电起 3.74–4.72 s） | 600 ms 延迟优化前测得 30.00 ms；优化后上电实测 **15.00 ms** | 10 / 10 轮就绪后立即发送 `tap` 均成功。 |
| 软重启 `end()` → `begin()`（10 轮，快速 `ADV_IND`） | **10 / 10**（`begin()` 后 0.30–4.28 s） | **15.00 ms**（10 / 10） | 10 / 10 轮 `tap` 成功，Android Input 实测收到 `DOWN`/`UP` 事件。 |
| 定向广播对照（`ADV_HDC_DIRECT_IND` 1.5 s 与 `ADV_LDC_DIRECT_IND` 5.0 s → 回退 `ADV_IND`，各 5 轮） | 定向阶段 **0 / 10**；回退无定向后 **10 / 10** | — | AmebaD 预编译栈关闭了 LL Privacy（`F_BT_LE_PRIVACY_SUPPORT=0`），Android 会轮换 RPA，导致发往已解析 Identity Address 的定向广播均被忽略，直到切回无定向 `ADV_IND` 才连上；因此库内保留快速无定向 `ADV_IND`。 |

对比之下，v0.4.0（AmebaD 3.1.7、`GAP_ADTYPE_FLAGS_LIMITED`、200–300 ms 广播、未启用 LE SC 与 `RemoteWake`）在同一块开发板和同一台平板上 60 秒窗口内自动重连为 **0 / 10**。自动重连仍取决于具体 Android 厂商蓝牙栈策略；从 v0.4.0 升级后请先在 Android 取消旧配对再重新配对一次，使新的安全与 HID 标志生效。

**非阻塞缓动、取消与局域网 HTTP/TCP 实测（v0.6.0）。** 在小米 Pad 6 Pro（Android 15）上运行 `SerialCommand`（`15.00 ms` 连接间隔、`1 ms` 周期调用 `touch.update()`），通过 Android `getevent` 实测 `4000 → 28000`（`600 ms`、30 步）滑动的 4 种曲线（`linear`、`easeinout`、`easein`、`easeout`）均严格单调、起止坐标精确（`4000` 至 `28000`），其中 `easeinout` 在 300 ms 中点精确落在 `16000`（按连接 epoch 缓存已绑定 CCCD 查询结果，消除了 1 kHz 轮询反复读取 FTL Flash 导致的 ~33% FreeRTOS SysTick 变慢问题）。在 `3000 ms` 慢速滑动中途发送 `cancel` 后，Android 立即在当前位置（`X = 9696`）收到 `BTN_TOUCH UP` 且 `isBusy()` 归零，后续 `tap` 正常送达。在 `WiFiHttpControl` 中，通过 `BW16-Touch-Setup`（`http://192.168.1.1`）SoftAP 网页配网写入 `FlashMemory` 并自动重启切入 Station 后，BLE 绑定完好（`bonds = 1`、`ble_ready = 1`、`15.00 ms`），UDP 4210 广播与 mDNS（`_bw16touch._tcp` 与 `Ameba_XXXXXX.local`）均正常发现，实测 `GET /status`（`29.3 ms`）、非阻塞 `POST /px/.../swipe/.../easeinout`（`41.4 ms`）、并发 `409 Touch busy`、中途 `POST /cancel`（`22.5 ms`、Android 立即抬手）及 `?sync=1`（`83.3 ms`）全部通过。烧录 `WiFiTcpControl` 后免重配直接复用 Flash 凭据，UDP/mDNS 正常广播 `proto=tcp`，50 次 TCP 长连接 `ping` RTT 实测 **最小 4.77 ms / 中位数 7.25 ms / P95 10.04 ms**，原生流式 `press`/`move`/`release` 轨迹完整，滑动中途 `info`/`ping`/`cancel` 响应 `8.6–10.9 ms` 且支持新客户端无缝接管。

**双指多点触控实测（v1.0.0）。** 在小米 Pad 6 Pro（Android 15）+ AmebaD `3.2.0-build20260109` 上取消旧配对并重新配对一次后（稳定连接间隔 `15.00 ms`），Linux `hid-multitouch` 准确识别出 `ABS_MT_SLOT` `0..1`、`ABS_MT_POSITION_X/Y` `0..32767` 与 `ABS_MT_TRACKING_ID` `0..65535`。通过 `SerialCommand` + Android `getevent` 验证：单指 `tap` 完全向下兼容（`max_concurrent = 1`）；`pinch` 外扩（`5000 → 17000`、`600 ms`、30 步、`easeinout`）双槽均以 31/31 帧零丢帧精确送达（`13500 → 7500` 与 `18500 → 24500`，`max_concurrent = 2`）并同步抬起；`pinch` 捏合（`18000 → 4000`）与竖向 `twoFingerSwipe`（`24000 → 8000`，间距 `6000`）双槽起止坐标精确；对 `3000 ms` 慢速缩放中途发送 `cancel` 后，双槽立即在当前坐标（`X = 11840` / `20160`）同时收到 `ABS_MT_TRACKING_ID ffffffff` 与 `BTN_TOUCH UP` 且 `isBusy()` 归零。在平板浏览器运行 `tools/gesture-lab/` 验收页，由 BW16 真机分别通过串口和局域网 `WiFiTcpControl` 完成了**双指放大**（实测 **`2.83×`**）、**双指缩小**（实测 **`0.35×`**）、**双指滑动**以及单指**长按排序**回归（`B、C、A`），TCP 指令响应 `11.6–14.3 ms`、`releaseall` `5.7 ms`、中途 `cancel` `10.1 ms`；局域网 `WiFiHttpControl` 验证通过 `v=1.0.0` UDP 发现、`POST /px/.../pinch/...`（异步 `40.5 ms` / `?sync=1` `685.3 ms`）、`POST /px/.../twoswipe/...`（`?sync=1` `641.1 ms`）、并发 `409 Touch busy`、中途 `POST /cancel`（`45.3 ms`）及非法跨度 `400` 校验。

## HID 报告

库采用双指并行（Parallel Mode）Digitizers / Touch Screen Report Map，包含 **Report ID 1** 输入报告与 **Report ID 2** Feature 报告：

- **输入报告（Report ID 1，共 13 字节，可装入默认 20 字节 ATT Notify 负载）**：
  - 字节 `0..5`：触点槽 0（`Tip Switch` 1 位 + 7 位填充、`Contact Identifier` 8 位、小端 `X` 16 位 `0..32767`、小端 `Y` 16 位 `0..32767`）。
  - 字节 `6..11`：触点槽 1（相同 6 字节结构）。
  - 字节 `12`：`Contact Count`（单指帧为 `1`，双指帧为 `2`）。
- **Feature 报告（Report ID 2，1 字节，GATT Report Reference Type `0x03`）**：返回 `Contact Count Maximum = 2`（Usage `0x55`），使 Linux/Android `hid-multitouch` 驱动准确分配两个独立触点槽（`ABS_MT_SLOT 0..1`）。
- **保留输出报告（Report ID 1，1 字节）**：避免 AmebaD 3.1.7 初始化零个输出报告时调用 `malloc(0)`。

单指抬起时清除槽 0 的 `Tip Switch` 且 `Contact Count = 1`；双指同时抬起时在同一帧内同时清除两槽的 `Tip Switch` 且 `Contact Count = 2`。Report ID 由 GATT Report Reference 描述符（`0x2908`）独立携带。

## 回归测试

[主机回归测试](tests/README.md)覆盖断线重连、定时路径、BLE 安全/就绪/绑定/生命周期、缓动曲线与非阻塞 `update()`/`cancel()`，以及双指多点触控描述符、触点打包、`pinch()` 与 `twoFingerSwipe()`。GitHub Actions CI 自动执行 `arduino-lint --compliance strict --library-manager submit`、CMake/CTest 主机单测、Chrome CDP 验收回归，以及 AmebaD 3.1.7 与 3.2.0-early 全示例编译检查。

## 许可

[MIT License](LICENSE)。
