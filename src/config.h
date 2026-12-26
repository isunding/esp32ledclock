#pragma once
#include <Arduino.h>

// ---------------- 引脚（可在 platformio.ini 的 build_flags 覆盖） ----------------
#ifndef CLOCK_SDA
#define CLOCK_SDA 8          // DS3231 SDA
#endif
#ifndef CLOCK_SCL
#define CLOCK_SCL 9          // DS3231 SCL（strapping 引脚，模块上拉保证复位为高）
#endif
#ifndef TM_CLK
#define TM_CLK 2             // TM1637 CLK
#endif
#ifndef TM_DIO
#define TM_DIO 3             // TM1637 DIO
#endif

#ifndef FW_VERSION
#define FW_VERSION "1.2.4"
#endif

// ---------------- 网络 ----------------
// 出厂默认 Wi-Fi：仓库中留空（首次启动 / 恢复出厂设置后直接进入配网热点）。
// 如需自定义，可在 platformio.ini 的 build_flags 里 -D 覆盖，勿把真实密码提交进仓库。
#ifndef DEFAULT_WIFI_SSID
#define DEFAULT_WIFI_SSID   ""
#endif
#ifndef DEFAULT_WIFI_PASS
#define DEFAULT_WIFI_PASS   ""
#endif
#define AP_SSID_PREFIX      "LED-Clock-"
#define AP_PASSWORD         "clock1234"
#define HOSTNAME            "ledclock"
#define WIFI_CONNECT_TIMEOUT_MS 12000UL   // 单个窗口内每轮 STA 连接超时
#define WIFI_CONNECT_TRIES      2         // 校时窗口内连接尝试次数（失败后进入退避重试）
#define WIFI_RETRY_INTERVAL_MS  20000UL   // STA 模式掉线后的重连尝试间隔
// 发射功率：部分 Mesh / WPA2-WPA3 混合路由器对满功率 STA 返回 reason=2 (AUTH_EXPIRE)，
// 降功率反而能稳定关联（SuperMini 天线小，满功率近距离易失真）
#define WIFI_TX_POWER           WIFI_POWER_8_5dBm

// ---------------- Wi-Fi 休眠规则（网页单选） ----------------
// 规则决定 Wi-Fi 何时上线：重启/上电窗口与每次对时窗口时长 = wifiWinSec（默认 300 s）；
// 窗口内有网页访问（活跃）则持续保活，活跃停止 idleSec 后关断；其余时间 WIFI_OFF 射频断电。
enum WifiRule : uint8_t {
  WIFI_RULE_ALWAYS    = 0,   // 常在线：不关闭 Wi-Fi（仅 modem sleep）
  WIFI_RULE_HALF_HOUR = 1,   // 每半点校时（本地 :00 / :30）【默认】
  WIFI_RULE_HOURLY    = 2,   // 每整点校时（本地 :00）
  WIFI_RULE_6H        = 3,   // 每 6 小时校时（本地 00:00 / 06:00 / 12:00 / 18:00）
  WIFI_RULE_DAILY     = 4    // 每天 03:00 校时
};
#define WIFI_RULE_MAX         WIFI_RULE_DAILY
#define DEFAULT_WIFI_RULE     WIFI_RULE_HALF_HOUR
#define DEFAULT_BOOT_WIN_SEC  180         // 初始上电/重启后不休眠窗口（秒）
#define DEFAULT_WIFI_WIN_SEC  300         // 每次校时窗口时长（秒）
#define WIFI_WIN_MIN          30
#define WIFI_WIN_MAX          1800
#define WIFI_HOLD_MS          1800000UL   // “保持在线”时长 30 分钟
#define DEFAULT_IDLE_SEC      60          // 活跃停止后的空闲关断（秒）
#define IDLE_MIN              10
#define IDLE_MAX              3600

// ---------------- 网页主题（保存在 NVS，断电/重启后网页自动读取） ----------------
// uiTheme : 0=跟随系统  1=浅色  2=深色
// uiAccent: 0=蓝色(默认) 1=青色 2=绿色 3=紫色 4=橙色 5=玫红 6=琥珀
#define UI_THEME_MAX       2
#define UI_ACCENT_MAX      6
#define DEFAULT_UI_THEME   0
#define DEFAULT_UI_ACCENT  0

// ---------------- 时间 ----------------
#define MIN_VALID_EPOCH     1704067200LL  // 2024-01-01T00:00:00Z
#define MAX_VALID_EPOCH     4102444800LL  // 2100-01-01T00:00:00Z
#define RTC_SYNC_PERIOD_MS  60000UL       // 每分钟用 DS3231 校准一次软时钟
#define RTC_RETRY_PERIOD_MS 30000UL       // DS3231 不在线时的重探测间隔

// ---------------- NTP ----------------
#define NTP_MAX_SERVERS     4
#define NTP_MIN_INTERVAL    30UL          // 秒
#define NTP_MAX_INTERVAL    86400UL       // 秒
#define NTP_TIMEOUT_MS      1500UL
#define NTP_FAILOVER_DELAY_MS 300UL       // 单台失败后切下一台的间隔
#define NTP_BACKOFF_BASE_S  30UL          // 全部失败后的退避：30,60,120,240... 封顶为轮询间隔

#define TZ_MIN_LIMIT        (-720)
#define TZ_MAX_LIMIT        (840)

#define DEFAULT_NTP1        "ntp.aliyun.com"
#define DEFAULT_NTP2        "ntp.tencent.com"
#define DEFAULT_NTP3        "cn.pool.ntp.org"
#define DEFAULT_NTP4        ""

#define DEFAULT_POLL_SEC    3600UL
#define DEFAULT_BRI_DAY     5
#define DEFAULT_BRI_NIGHT   1
#define DEFAULT_NIGHT_EN    true
#define DEFAULT_NIGHT_START (23 * 60)
#define DEFAULT_NIGHT_END   (7 * 60)
#define DEFAULT_COLON_BLINK true

struct ClockSettings {
  char     wifiSsid[33];
  char     wifiPass[65];
  int16_t  tzMin;                         // UTC 偏移（分钟），默认 480
  char     ntp[NTP_MAX_SERVERS][64];
  uint32_t pollSec;
  uint8_t  briDay;                        // 0..7
  uint8_t  briNight;                      // 0..7
  bool     nightEn;
  uint16_t nightStart;                    // 0..1439（当天分钟数）
  uint16_t nightEnd;
  bool     colonBlink;
  // Wi-Fi 休眠规则（单选，见 WifiRule）
  uint8_t  wifiRule;
  uint16_t bootWinSec;                    // 初始上电/重启后不休眠窗口（秒），默认 180
  uint16_t wifiWinSec;                    // 每次校时窗口时长（秒），默认 300
  uint16_t idleSec;                       // 活跃停止后的空闲关断（秒）
  // 网页主题（NVS 保存）
  uint8_t  uiTheme;                       // 0=跟随系统 1=浅色 2=深色
  uint8_t  uiAccent;                      // 0=蓝色 … 6=琥珀
};