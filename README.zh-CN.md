# ESP32 LED Clock

基于 ESP32-C3 SuperMini、DS3231 实时时钟和 TM1637 四位 LED 数码管的网络时钟。NTP 对时、RTC 保持走时、自带响应式 Web 页面、支持 Web OTA，并在非校时窗口关闭 Wi-Fi 射频以降低功耗。

[English](README.md) | 简体中文

## 功能特性

- **NTP 对时**：最多 4 台服务器，按顺序尝试；单台超时 1.5 s；失败自动切换下一台，全部失败后按 30/60/120/240/480 s 指数退避（封顶为轮询间隔）。支持直接填写 IP 地址。
- **DS3231 RTC**：内部存 UTC。系统时钟每分钟用 RTC 校准一次；每次 NTP 对时或手动设时后回写 RTC。网页可查看 RTC 温度。
- **TM1637 显示**：`HH:MM`、冒号闪烁、亮度 0–7、支持跨零点的夜间自动调暗；时间无效时显示 `--:--`；总线出错后 1 秒重试并整屏重写，接线恢复后无需重启即可点亮。
- **Wi-Fi 节能窗口**：5 种规则（常在线、每半点、每整点、每 6 小时、每天 03:00）。窗口之外射频完全关闭；打开网页视为活跃并保持在线；网页可“保持在线 30 分钟”或“立即休眠”。
- **配网热点**：未保存 Wi-Fi 或上电窗口内首次连接失败时，开启 `LED-Clock-XXXX` 热点（密码 `clock1234`，强制门户 DNS）进行配置。
- **Web 界面**：时钟、校时、设置、升级、设备信息 5 个页面；数字 + 双表盘实时时钟；2 秒状态轮询；跟随系统/浅色/深色主题；7 种强调色；中文界面；手机端适配。
- **Web OTA 与恢复出厂**：浏览器上传 `firmware.bin` 升级；配置保存在芯片 NVS。
- **诊断信息**：48 行 RAM 环形日志、每台 NTP 服务器统计、芯片/堆内存/网络详情。

## 硬件组成

| 器件 | 模块 | 数量 | 说明 |
| --- | --- | --- | --- |
| 主控 + Wi-Fi | ESP32-C3 SuperMini（4 MB Flash，USB-C） | 1 | 3.3 V 逻辑 |
| 实时时钟 | DS3231 模块（I2C，地址 0x68，带后备电池） | 1 | 3.3 V 供电 |
| 显示 | TM1637 四位七段数码管模块 | 1 | 5 V 供电 |

完整清单、模块型号差异与供电说明见 [docs/BOM.zh-CN.md](docs/BOM.zh-CN.md)。

### 接线

| ESP32-C3 SuperMini | DS3231 | TM1637 |
| --- | --- | --- |
| 3V3 | VCC | — |
| 5V | — | VCC |
| GND | GND | GND |
| GPIO8 | SDA | — |
| GPIO9 | SCL | — |
| GPIO3 | — | CLK |
| GPIO4 | — | DIO |

- DS3231 的 VCC 必须接 3.3 V，不要接 5 V。
- TM1637 的 VDD 要求 5 V ±10%（4.5–5.5 V），低于 4.5 V 时芯片可能不应答。
- 直接使用模块自带上拉：DS3231 模块已上拉 SDA/SCL，TM1637 模块在 CLK/DIO 上有 10 kΩ 上拉；不需要额外电阻或指示灯。
- 默认引脚在 `platformio.ini` 的 `build_flags` 中定义：`CLOCK_SDA=8`、`CLOCK_SCL=9`、`TM_CLK=3`、`TM_DIO=4`、`FW_VERSION="1.2.4"`。
- TM1637 引脚图见 [docs/TM1637_pinout.png](docs/TM1637_pinout.png)。

## 编译与烧录

依赖：PlatformIO Core（或 PlatformIO IDE）、Python 3.9+。

```bash
# 编译
pio run -e esp32c3

# USB 烧录（把 COMx 换成实际串口）
pio run -e esp32c3 -t upload --upload-port COMx
```

`tools/embed_web.py` 作为 PlatformIO 预处理脚本，每次编译前把 `web/*`（HTML、CSS、JS）打包进 `src/web_page.h`。修改网页请改 `web/` 下的文件，不要直接改 `web_page.h`。

仓库不包含任何 Wi-Fi 凭据。首次启动或**恢复出厂设置**后，设备开启 `LED-Clock-XXXX` 热点（密码 `clock1234`），连接后访问 `http://192.168.4.1/` 配置 Wi-Fi、时区和 NTP。如需编译自己的默认 Wi-Fi，用 build_flags 传入，不要写回 `config.h`：

```ini
build_flags =
    -D DEFAULT_WIFI_SSID=\"your-ssid\"
    -D DEFAULT_WIFI_PASS=\"your-password\"
```

## Web OTA 升级

固件采用 HTTP OTA（`POST /api/ota`，multipart 字段 `firmware`），不使用 ArduinoOTA/espota。

- 浏览器：打开 `/upgrade`，选择 `.pio/build/esp32c3/firmware.bin`，点击“上传并升级”。
- 命令行：

```bash
curl -F "firmware=@.pio/build/esp32c3/firmware.bin;filename=firmware.bin" http://<设备IP>/api/ota
```

固件写入另一 OTA 分区后自动重启。如果定时窗口即将关闭，先延长在线时间（`POST /api/wifi`，`action=hold&on=1`），或在上电窗口内上传。`platformio.ini` 里的 `esp32c3ota` 环境使用 `espota`，但固件没有 ArduinoOTA 监听，请使用上面的 HTTP 方式。

## Web 界面

| 路径 | 页面 | 内容 |
| --- | --- | --- |
| `/` | 时钟 | 数字时钟与本地/UTC 表盘、网络/RTC/NTP/运行时间卡片、快捷操作、Wi-Fi 休眠计划 |
| `/time` | 校时 | 各 NTP 服务器统计、当前对时状态、手动设时 |
| `/settings` | 设置 | Wi-Fi 扫描与账号密码、休眠规则与窗口时长、4 台 NTP 服务器、轮询间隔、时区、显示调暗、冒号闪烁 |
| `/upgrade` | 升级 | 固件上传进度条、当前固件信息、恢复出厂设置 |
| `/device` | 设备信息 | 固件、芯片、Flash、堆内存、显示/驱动计数、网络、时钟/NTP 状态、实时日志 |

顶栏按钮可切换主题（跟随系统 / 浅色 / 深色）和强调色（蓝、青、绿、紫、橙、玫红、琥珀），选择保存在 NVS。

## Wi-Fi 休眠规则

| 值 | 规则 | 上线窗口 |
| --- | --- | --- |
| 0 | 常在线 | 不关闭（仅 modem sleep，功耗最高） |
| 1 | 每半点校时（默认） | 本地 `:00` 和 `:30`，每次持续 `wifiWinSec` |
| 2 | 每整点校时 | 本地 `:00` |
| 3 | 每 6 小时校时 | 本地 00:00 / 06:00 / 12:00 / 18:00 |
| 4 | 每天校时 | 本地 03:00 |

- 上电或重启后先开放 `bootWinSec`（默认 180 s）；若该窗口内始终连不上 Wi-Fi，开启配网热点。
- 任意 HTTP 请求都算活跃：关闭时间推到 `最后请求时间 + idleSec`（默认 60 s），页面开着期间设备保持在线。
- “保持在线 30 分钟”覆盖当前截止时间；“立即休眠”在响应发出约 0.6 s 后关闭 Wi-Fi。
- 校时窗口连接失败后按 2、4、8、16、32 分钟逐次退避重试。

## 默认设置

| 项目 | 默认值 |
| --- | --- |
| 时区 | UTC+8（480 分钟） |
| NTP 服务器 | `ntp.aliyun.com`、`ntp.tencent.com`、`cn.pool.ntp.org`、空 |
| 轮询间隔 | 3600 s（30–86400） |
| 亮度 | 白天 5，夜间 1（0–7） |
| 夜间调暗 | 开启，23:00 → 07:00 |
| 冒号闪烁 | 开启（1 Hz） |
| 休眠规则 | 1（每半点校时） |
| 窗口时长 | 上电 180 s / 校时 300 s / 活跃停止后关闭 60 s |
| Web 界面 | 主题跟随系统，强调色蓝色 |

## 目录结构

```
.
├── platformio.ini          PlatformIO 环境与编译参数
├── partitions.csv          NVS + 双 OTA 分区 + coredump
├── src/
│   ├── main.cpp            启动、时间/显示刷新、Wi-Fi 窗口状态机、设置接口
│   ├── config.h            引脚、默认值、超时与范围限制
│   ├── settings.*          NVS 配置读写
│   ├── sntp_client.*       非阻塞 SNTP 客户端（故障切换/退避）
│   ├── rtc_ds3231.*        DS3231 I2C 驱动（UTC 存储、OSF 处理、温度）
│   ├── display_tm1637.*    TM1637 两线驱动（ACK 统计、自动恢复）
│   ├── web_server.*        HTTP 路由、状态/设置 JSON、OTA、配网 DNS
│   └── web_page.h          由 tools/embed_web.py 生成
├── web/                    各 HTML 页面、style.css、app.js（改这里）
├── tools/
│   ├── embed_web.py        将 web/* 打包为 src/web_page.h
│   ├── draw_pinout.py      生成 docs/TM1637_pinout.png
│   └── serial_log.py       通过 USB 复位并打印启动诊断
├── docs/
│   ├── ARCHITECTURE.zh-CN.md  固件与网页架构
│   ├── BOM.zh-CN.md           物料清单
│   └── TM1637_pinout.png      TM1637 DIP20/SOP20 引脚图
├── CHANGELOG.zh-CN.md
├── LICENSE                 MIT
└── README.zh-CN.md
```

## 文档

- [架构说明](docs/ARCHITECTURE.zh-CN.md) —— 启动流程、主循环、时间链路、Wi-Fi 窗口状态机、Web 服务、存储与 OTA。
- [物料清单](docs/BOM.zh-CN.md) —— 器件、数量、接线与模块选型说明。
- [更新日志](CHANGELOG.zh-CN.md)

## 许可证

MIT，见 [LICENSE](LICENSE)。