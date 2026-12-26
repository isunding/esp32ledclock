# 架构说明

ESP32-C3 网络时钟（固件 1.2.4）的固件与网页架构。

[English](ARCHITECTURE.md) | 简体中文

## 1. 总览

```mermaid
flowchart LR
    USB[USB-C 5V] --> MCU[ESP32-C3 SuperMini]
    MCU -- I2C, GPIO8/9, 100 kHz --> RTC[DS3231 RTC<br/>UTC + 温度]
    MCU -- 两线, GPIO3/4 --> LED[TM1637<br/>四位数码管]
    MCU -- 2.4 GHz Wi-Fi --> AP[路由器]
    AP -- UDP/123 --> NTP[NTP 服务器]
    PHONE[手机 / 电脑浏览器] -- HTTP :80 --> MCU
```

固件是单线程、协作式 Arduino 程序，没有 FreeRTOS 任务或定时器：主循环依次调用各子系统；凡是需要等待的环节（NTP、Wi-Fi 连接、Web 请求、重启）都写成非阻塞状态机。

## 2. 模块划分

| 文件 | 职责 |
| --- | --- |
| `src/main.cpp` | 全局状态、启动流程、主循环、时间/显示刷新、Wi-Fi 窗口状态机、设置表单处理、状态/设置 JSON、日志环形缓冲 |
| `src/config.h` | 引脚宏、固件版本、默认值、超时与范围限制、`ClockSettings` 结构 |
| `src/settings.*` | NVS 命名空间 `clock` 的配置读写、范围钳制、`HH:MM` 解析与格式化 |
| `src/sntp_client.*` | 非阻塞 SNTP 客户端：请求/响应、偏移与往返时延、每台服务器统计、故障切换与退避 |
| `src/rtc_ds3231.*` | DS3231 I2C 驱动：探测、UTC 读写、OSF 处理、温度、`toUnix` |
| `src/display_tm1637.*` | TM1637 两线位操作驱动：段码、亮度、`HH:MM`、`--:--`、ACK 计数 |
| `src/web_server.*` | HTTP 路由、HTML 占位符注入、配网 DNS、OTA 上传处理 |
| `src/web_page.h` | 由 `tools/embed_web.py` 从 `web/*` 生成，以 PROGMEM 嵌入 |
| `web/*.html`、`web/style.css`、`web/app.js` | Web 前端源码（修改这里后重新编译） |
| `tools/embed_web.py` | PlatformIO 预处理脚本，重新生成 `src/web_page.h` |
| `tools/draw_pinout.py`、`tools/serial_log.py` | 引脚图生成脚本、USB 复位与启动诊断脚本 |

## 3. 启动流程

`setup()` 依次执行：

1. 串口 115200，等待 USB CDC 主机最多 1.5 s。
2. `settingsLoad(gSet)`：读取 NVS 命名空间 `clock`；不存在则用默认值，所有字段按范围钳制。
3. TM1637 初始化（`TM_CLK`、`TM_DIO`），亮度 `briDay`，显示 `--:--`。
4. I2C 初始化：`Wire.begin(CLOCK_SDA, CLOCK_SCL)`，100 kHz，超时 50 ms。探测 `0x68` 的 DS3231；时间有效则写入系统时钟（`settimeofday`）；无效（OSF 置位或字段越界）则等待 NTP 或手动设时。
5. NTP 客户端初始化；`onSynced` 回调负责回写 RTC 并重排下一次校时窗口。
6. Wi-Fi 初始化：`WiFi.persistent(false)`、STA 模式、主机名 `ledclock`、自动重连、modem sleep、发射功率 8.5 dBm。配网热点 SSID 为 `LED-Clock-` 加 MAC 末 4 位十六进制。
7. 启动 Web 服务（`webBegin()`）。
8. 已保存 SSID 则打开上电窗口（`WIN_BOOT`，默认 180 s）并连接；未保存（出厂状态）直接进入配网热点。

## 4. 主循环

```cpp
void loop() {
  webLoop();        // 处理 HTTP 请求与配网 DNS
  netTick();        // Wi-Fi 窗口状态机、重连、截止时间
  gNtp.loop(...);   // 已联网时推进 SNTP 请求/响应
  rtcTick(false);   // 读取 DS3231，每 60 s 校准系统时钟
  displayTick();    // 内容变化时才刷新 TM1637
  // 检查定时重启，然后 delay(5)
}
```

- `rtcTick` 每 60 s（`RTC_SYNC_PERIOD_MS`）用 DS3231 校准系统时钟；若 RTC 无效而系统时间有效，则把系统时间回写 RTC。
- `displayTick()` 做脏检测：仅在小时、分钟、冒号状态或生效亮度变化时写屏。写屏出现 ACK 失败会标记无效，1 秒后整屏重写。
- 循环延时 5 ms。所有等待都基于截止时间判断，NTP 或 Wi-Fi 重试期间 Web 服务仍可响应。

## 5. 时间链路

```
NTP 响应 ──► settimeofday() ──► onNtpSynced() ──► DS3231::writeUtc() ──► displayInvalidate()
                    │
DS3231（每 60 s）──┴──► |RTC − 系统| ≥ 1 s 时 settimeofday(RTC)
手动设时 (/api/time) ──► settimeofday() + DS3231::writeUtc()
```

- 系统时钟、DS3231 和 NTP 时间戳统一用 UTC；本地时间只在显示和网页里用 `tzMin`（默认 480 = UTC+8）换算。
- 有效时间范围 2024-01-01 至 2100-01-01 UTC（`MIN_VALID_EPOCH` / `MAX_VALID_EPOCH`），NTP、手动设时和 RTC 写入都受此限制。
- 时间无效时数码管显示 `--:--`，网页时钟停止更新（不用浏览器本地时间外推）。
- RTC 有效要求 `OSF == 0` 且日期时间字段合法；`writeUtc()` 写完会清除 OSF。

## 6. Wi-Fi 节能窗口状态机

用两个枚举描述网络状态：

- `NetMode`：`NET_OFF`、`NET_CONNECTING`、`NET_STA`、`NET_PORTAL`。
- `WifiWindow`：`WIN_OFF`、`WIN_BOOT`、`WIN_SYNC`、`WIN_SERVICE`、`WIN_HOLD`、`WIN_PORTAL`。

### 6.1 开窗与关窗

- 开窗调用 `esp_wifi_start()`（驱动不 deinit，复用 netif 和配置），设置发射功率、开启 modem sleep，再 `WiFi.begin()`。
- 关窗调用 `MDNS.end()` 和 `esp_wifi_stop()`，停止射频和 MAC；下次开窗只需 `esp_wifi_start()`。
- `windowDeadline` 是关闭时刻。`httpSeen` / `lastHttpAt` 会把它推到 `最后请求时间 + idleSec`；OTA 上传时 `otaBusy` 关闭 modem sleep，并把截止时间维持在 30 s 之后。
- `wifiRule == 0`（常在线）时每个循环都顺延截止时间，射频不关闭。

### 6.2 窗口调度

`scheduleNextSyncWindow()` 按本地时间（`tzMin`）对齐边界：

| 规则 | 周期 | 边界偏移 |
| --- | --- | --- |
| 1 每半点校时 | 1800 s | 本地 :00 / :30 |
| 2 每整点校时 | 3600 s | 本地 :00 |
| 3 每 6 小时 | 21600 s | 本地 00:00、06:00、12:00、18:00 |
| 4 每天 | 86400 s | 本地 03:00 |
| 0 常在线 | — | 无定时窗口 |

时间尚未有效时退化为按周期等待。

### 6.3 连接结果

| 情况 | 处理 |
| --- | --- |
| STA 连接成功 | 进入 `NET_STA`，`onStaConnected()`：启动 mDNS `ledclock.local`、`gNtp.requestNow()`、记录日志 |
| 上电窗口 12 s 内未连上 | 启动配网热点（`NET_PORTAL`），STA 在后台继续重试 |
| 其他窗口 12 s 内未连上 | 再试一次（`WIFI_CONNECT_TRIES = 2`）后关窗；若是校时窗口，`syncFailCount` 累加并按 2/4/8/16/32 分钟退避重试 |
| 窗口内 STA 掉线 | 每 20 s 重连一次（`WIFI_RETRY_INTERVAL_MS`），窗口截止时间仍然生效 |
| 配网模式下 STA 连上 | 关闭热点和门户，进入服务窗口 |
| 窗口被网页活跃保持打开时到达校时边界 | 直接再触发一次 NTP 对时，不关窗 |

### 6.4 配网热点

- AP SSID `LED-Clock-XXXX`，密码 `clock1234`，模式 `WIFI_AP_STA`，保证 STA 继续重连。
- `webStartPortal()` 启动 DNS 服务（对所有域名应答），HTTP `onNotFound` 把 GET 请求 302 到 `http://192.168.4.1/`。
- 保存新的 Wi-Fi 账号后，延迟 800 ms（等响应发完）执行重连。

## 7. 显示子系统（TM1637）

- 两个 GPIO 位操作：位延时 5 µs，字节间隔 500 µs（该模块字节紧挨着发会全部 NACK，间隔每次刷新只多约 3 ms）。
- 第 9 个时钟前在 DIO 上用 `INPUT_PULLUP` 采样 ACK；成功/失败字节数累计为 `ackOk`、`ackFail`，在设备信息页显示。
- 每次写数据后都重发显示控制命令 `0x88 | level`。接触不良导致芯片进入显示关闭状态时，下一次刷新即可重新点亮，无需重启。
- `displayTick()` 逻辑：
  - 时间无效 → 日间亮度显示 `--:--`；
  - 时间有效 → 本地 `HH:MM`，开启时冒号 1 Hz 闪烁（`colonBlink`）；
  - 处于夜间时段（`nightEn`、`nightStart`→`nightEnd`，可跨零点）用 `briNight`，否则 `briDay`；
  - 写屏过程中 ACK 失败：标记无效，1 秒后重试。

## 8. DS3231 驱动

- I2C 地址 `0x68`，100 kHz。使用寄存器：`0x00` 时间、`0x0E` 控制、`0x0F` 状态（OSF 为 bit7）、`0x11` 温度。
- 读数兼容 12/24 小时制；年份 2000–2099，支持世纪位。
- 内部存 UTC；写入时按 UTC 计算星期。
- `readTemp()` 返回符号扩展的整数部分加两位小数（0.25 °C 分辨率）。
- `toUnix()` 使用 civil-from-days 算法，不依赖 `mktime` 和时区库。

## 9. NTP 客户端

- 48 字节 SNTP 报文，首字节 `0x23`（LI=0、VN=4、mode=3 客户端）。发送时间戳保存在 `txStamp_`，回包必须与 originate 字段一致。
- 回包校验：mode 为 4、LI ≠ 3、stratum 1–15、接收/发送时间戳非零。
- 偏移与往返时延公式：

  ```
  offset = ((T2 − T1) + (T3 − T4)) / 2
  delay  = (T4 − T1) − (T3 − T2)
  ```

  系统时间设为 `T4 + offset`；`T4` 在收到 UDP 包的第一时刻记录。
- 最多 4 台服务器按配置顺序尝试。单台超时 1.5 s，失败 300 ms 后切下一台；全部失败后按 30 s 左移退避（30/60/120/240/480 s），封顶为 `pollSec`。
- IPv4 字面地址用 `IPAddress::fromString()` 直接发送，主机名走 DNS。
- 服务器统计（`ok`、`fail`、最近成功时间/偏移/时延）存在 RAM，配置变更时相同主机保留统计，重启清零。
- 客户端非阻塞：仅在 Wi-Fi 已连接时推进；链路断开时中止当前请求，联网恢复后立即重试。

## 10. Web 服务与前端

### 10.1 路由

| 方法 | 路径 | 处理 |
| --- | --- | --- |
| GET | `/`、`/index.html` | 时钟页 |
| GET | `/time`、`/time.html` | 校时页 |
| GET | `/settings`、`/settings.html` | 设置页 |
| GET | `/upgrade`、`/upgrade.html`（兼容 `/system`） | 升级页 |
| GET | `/device`、`/device.html` | 设备信息页 |
| GET | `/style.css`、`/app.js` | 公共静态资源（`send_P` 从 PROGMEM 发送） |
| GET | `/api/status` | 完整状态 JSON（约 2 KB）：fw、uptime、mode、time、ui、rtc、wifi、ntp、servers、display、sys |
| GET | `/api/settings` | 设置 JSON |
| GET | `/api/scan` | 阻塞扫描 Wi-Fi，按 RSSI 排序最多 20 个 |
| GET | `/api/logs` | 纯文本 RAM 日志（最近 48 行） |
| POST | `/api/settings` | 校验并保存表单；凭据变化时安排 Wi-Fi 重连 |
| POST | `/api/sync` | 触发立即对时 |
| POST | `/api/wifi` | `action=hold&on=0|1` 或 `action=sleep` |
| POST | `/api/time` | 按 UTC 时间戳设置系统时钟和 DS3231 |
| POST | `/api/ui` | 主题与强调色写入 NVS |
| POST | `/api/reset` | 恢复默认配置并保存，0.8 s 后重启 |
| POST | `/api/ota` | multipart 固件上传（字段 `firmware`） |

所有路由入口先调用 `appWifiActivity()`，刷新 Wi-Fi 窗口使用的活跃时间戳。

### 10.2 HTML 模板注入

每个页面有 3 个占位符，在 `sendHtml()` 中按请求替换：

- `__UI_ATTR__` → `data-accent="..."`，若保存了固定主题再追加 `data-theme="light|dark"`；
- `__ACCENT_LABEL__`、`__THEME_LABEL__` → 按钮文字。

首屏颜色直接来自 NVS 而不依赖浏览器 localStorage，切换页面不闪错色。

### 10.3 前端行为（`web/app.js`）

- 每 2 秒轮询 `/api/status`，同时起到保活作用；通过 `clockstatus` / `clockoffline` 自定义事件驱动各页面渲染。
- 主题和强调色本地立即生效，并用 `keepalive: true` 调 `/api/ui` 保存，切换页面不会取消请求。页面加载后第一次收到状态时，以设备 NVS 保存的值为准。
- 时钟页根据 `utc`、`tzMin` 和请求往返中点计算设备时间；设备休眠或不可达时冻结并变暗，不用浏览器时间继续走。
- `initHints()` 把卡片里的 `p.hint` 文字移到标题旁的 `?` 标记：桌面悬停/聚焦显示，触摸屏点按展开；手机端提示固定在屏幕底部。
- 手机适配断点：920 px（单列布局）、720 px（首页表盘）、640 px（顶栏两行、表单单列、输入框 16 px、键值上下排列、校时表格卡片化）、380 px（更小的表盘和字号）；同时适配刘海屏安全区。

### 10.4 OTA 流程

1. 浏览器向 `/api/ota` 发送 `multipart/form-data`。
2. `UPLOAD_FILE_START` → `appSetOtaBusy(true)`（关闭 modem sleep、延长窗口）、`Update.begin(UPDATE_SIZE_UNKNOWN)`。
3. `UPLOAD_FILE_WRITE` → 分块 `Update.write()`。
4. `UPLOAD_FILE_END` → `Update.end(true)`，返回 `{"ok":true}`，1.5 s 后重启。
5. 任一步失败返回 HTTP 500 和 `Update` 错误字符串，旧固件继续运行。
6. 新固件从另一个 OTA 分区启动（由 `otadata` 选择 `app0`/`app1`）。

### 10.5 内存策略

- 所有网页资源编译时生成为 `static const char[] PROGMEM`，通过 `server.send_P` 直接发送，不整份复制到 RAM。
- JSON 每次请求用 `String` 现场拼接（按典型内容预留容量）；HTML 仅为了替换 3 个占位符而复制一份 `String`。
- 前端资源未压缩；整个网页包约占 77 KB Flash，主要 Flash 约束来自 1.875 MB 的应用分区。

## 11. 存储与分区

| 分区 | 类型 | 偏移 | 大小 | 用途 |
| --- | --- | --- | --- | --- |
| `nvs` | data/nvs | `0x9000` | 20 KB | Wi-Fi、时区、NTP、显示、休眠与界面设置 |
| `otadata` | data/ota | `0xE000` | 8 KB | 当前 OTA 分区选择 |
| `app0` | app/ota_0 | `0x10000` | 1.875 MB | 固件槽 0 |
| `app1` | app/ota_1 | `0x1F0000` | 1.875 MB | 固件槽 1 |
| `coredump` | data/coredump | `0x3D0000` | 64 KB | 崩溃转储区 |

NVS 命名空间 `clock` 的键：`ver`、`ssid`、`pass`、`tz`、`ntp1`–`ntp4`、`poll`、`bri`、`brin`、`nen`、`nst`、`net`、`colon`、`wrule`、`bwin`、`wwin`、`widle`、`utheme`、`uaccent`。

RAM 日志：环形缓冲 48 行 × 168 字节，带 `millis()/1000` 时间戳，同时输出到串口。

## 12. 设计约束

- 单核协作式循环，循环末尾延时 5 ms；阻塞操作（Wi-Fi 扫描约 2–3 s、OTA 上传）期间主循环暂停，Wi-Fi 扫描只从设置页触发。
- HTTP 服务没有鉴权和 TLS，面向可信局域网；配网热点使用固定密码 `clock1234`。
- 未实现 ArduinoOTA，OTA 只支持 HTTP multipart；`pio run -e esp32c3ota` / `espota` 无法连接设备。
- 本固件不支持 GPS 模块，时间来源为 NTP、DS3231 和手动设时。
- `src/web_page.h` 是生成文件，请修改 `web/` 后重新编译（或运行 `python tools/embed_web.py`）。
- 仓库不保存 Wi-Fi 凭据；需要默认账号时通过 build_flags 传入。
- `src/config.h` 的引脚兜底值会被 `platformio.ini` 的 `build_flags` 覆盖，改线时两处保持一致。