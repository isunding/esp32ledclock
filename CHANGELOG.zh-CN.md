# 更新日志

ESP32 LED Clock 固件与文档的主要变更。版本号与 `src/config.h` 中的 `FW_VERSION` 一致，格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)。

[English](CHANGELOG.md) | 简体中文

## [1.2.4] - 2026-12-26

仓库首次公开快照；此前的开发过程未纳入本 Git 历史。

### 新增

- ESP32-C3 + DS3231 + TM1637 时钟固件，单线程协作式主循环。
- 非阻塞 SNTP 客户端：最多 4 台服务器、按序故障切换、1.5 s 超时、指数退避、支持 IP 字面地址、每台服务器统计。
- DS3231 驱动：存 UTC、每 60 s 校准系统时钟、OSF 恢复、温度读取。
- TM1637 驱动：亮度 0–7、日间/夜间调暗（支持跨零点）、冒号闪烁、ACK 计数、接线异常后自动恢复显示。
- Wi-Fi 节能窗口状态机：常在线、每半点、每整点、每 6 小时、每天 03:00；上电窗口、校时窗口、访问保活、保持在线 30 分钟、立即休眠、失败退避、`LED-Clock-XXXX` 配网热点与强制门户 DNS。
- Web 界面：时钟（数字 + 本地/UTC 表盘）、校时、设置、升级、设备信息 5 个页面；2 秒状态轮询；实时 RAM 日志；Wi-Fi 扫描。
- 主题（跟随系统/浅色/深色）与强调色保存到 NVS，并在请求页面时直接注入，切换页面不闪错色。
- Web OTA：`POST /api/ota` 上传，双 OTA 分区、进度条、自动重启。
- 恢复出厂接口，配置持久化到 NVS 并做范围钳制。
- 手机端适配：顶栏两行、手机端表单单列、输入框 16 px 防止 iOS 自动放大、键值上下排列、校时服务器表格卡片化、`?` 提示底部浮层、刘海屏安全区。
- 中英文双语文档：README、架构说明、物料清单、更新日志。
- PlatformIO 预处理脚本 `tools/embed_web.py`（把 `web/*` 打包进 `src/web_page.h`）；辅助脚本 `tools/draw_pinout.py`、`tools/serial_log.py`。

### 变更

- 网页资源改为编译时从 `web/` 嵌入；`src/web_page.h` 为生成文件，不要手工修改。
- 顶栏结构由 `.top-right` 改为 `.top-actions`；页面主题/强调色属性改由服务端注入。

### 安全

- 移除 `src/config.h` 中硬编码的默认 Wi-Fi SSID 和密码。仓库默认值为空，首次启动或恢复出厂后直接进入配网热点；私有默认值可通过 `build_flags`（`DEFAULT_WIFI_SSID`、`DEFAULT_WIFI_PASS`）传入。

### 说明

- 未实现 ArduinoOTA，`pio run -e esp32c3ota`（`espota`）无法连接设备，请使用网页升级页或 HTTP `POST /api/ota`。
- 本固件不支持 GPS 模块，时间来源为 NTP、DS3231 和手动设时。
- HTTP 服务没有鉴权，仅适用于可信局域网；配网热点密码为 `clock1234`。