#include "app.h"
#include "web_server.h"
#include <WiFi.h>
#include <esp_wifi.h>
#include <ESPmDNS.h>
#include <Wire.h>
#include <sys/time.h>
#include <time.h>
#include <stdarg.h>
#include <math.h>
#include <esp_system.h>
#include <esp_ota_ops.h>

ClockSettings gSet;
Ds3231        gRtc;
Tm1637        gDisplay;
SntpClient    gNtp;

// ---------------- 轻量运行日志（RAM 环形缓冲，GET /api/logs 查看） ----------------
#define NLOG_LINES 48
#define NLOG_LEN   168
static char    nlogBuf[NLOG_LINES][NLOG_LEN];
static uint8_t nlogHead = 0;

static void nlog(const char* fmt, ...) {
  char msg[120];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(msg, sizeof(msg), fmt, ap);
  va_end(ap);
  char line[NLOG_LEN];
  snprintf(line, sizeof(line), "[%6lus] %s", (unsigned long)(millis() / 1000UL), msg);
  strlcpy(nlogBuf[nlogHead], line, NLOG_LEN);
  nlogHead = (uint8_t)((nlogHead + 1) % NLOG_LINES);
  Serial.println(line);
}

String appLogsText() {
  String out;
  out.reserve(NLOG_LINES * 96);
  for (int i = 0; i < NLOG_LINES; i++) {
    const char* l = nlogBuf[(nlogHead + i) % NLOG_LINES];
    if (l[0]) { out += l; out += '\n'; }
  }
  return out;
}

// ---------------- Wi-Fi 节能窗口状态机 ----------------
enum NetMode { NET_OFF, NET_CONNECTING, NET_STA, NET_PORTAL };
enum WifiWindow : uint8_t { WIN_OFF = 0, WIN_BOOT, WIN_SYNC, WIN_SERVICE, WIN_HOLD, WIN_PORTAL };

static NetMode    netMode = NET_OFF;
static WifiWindow winKind = WIN_OFF;
static uint32_t netModeSince = 0;
static uint32_t lastStaRetry = 0;
static bool     staUp = false;
static uint32_t wifiReconnectAt = 0;   // 非 0 表示待执行的重连时刻
static uint32_t rebootAt = 0;          // 非 0 表示待执行的定时重启时刻
static String   apSsidStr;

static uint32_t windowDeadline = 0;    // 当前窗口自动关闭时刻
static uint32_t lastHttpAt = 0;        // 最近一次 HTTP 请求时刻
static bool     httpSeen = false;      // 本窗口内是否有过 HTTP 访问
static uint32_t nextSyncAt = 0;        // 下次定时对时窗口时刻（按休眠规则对齐到本地时间边界）
static bool     otaBusy = false;
static uint32_t syncWinCount = 0, offCount = 0;
static uint8_t  connectTries = 0;      // 本次窗口内已发起的连接次数
static uint8_t  syncFailCount = 0;     // 连续失败的校时窗口数（失败退避用）
static uint32_t wndOpenCount = 0, wndFailCount = 0;

static void scheduleNextSyncWindow();

// ---------------- RTC 状态缓存（网页展示用） ----------------
static bool     rtcPresent = false;
static bool     rtcValid = false;
static float    rtcTemp = NAN;
static uint32_t lastRtcTick = 0;

// ---------------- 显示状态缓存 ----------------
static int  dispH = -1, dispM = -1;
static bool dispColon = false;
static bool dispValid = false;
static bool dispDashes = false;
static int  dispBri = -1;

String jsonEscape(const String& s) {
  String o;
  o.reserve(s.length() + 8);
  for (unsigned i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') o += '\\';
    if ((uint8_t)c < 0x20) continue;
    o += c;
  }
  return o;
}

// ---------------------------------------------------------------- 时间与显示
static void applyTimeUtc(int64_t utcSec) {
  struct timeval tv;
  tv.tv_sec = (time_t)utcSec;
  tv.tv_usec = 0;
  settimeofday(&tv, nullptr);
}

static void displayInvalidate() {
  dispH = -1;
  dispM = -1;
  dispValid = false;
  dispBri = -1;
}

// [start, end) 可跨零点；start == end 或未启用视为不生效
static bool inNight(uint16_t mins) {
  if (!gSet.nightEn || gSet.nightStart == gSet.nightEnd) return false;
  if (gSet.nightStart < gSet.nightEnd) return mins >= gSet.nightStart && mins < gSet.nightEnd;
  return mins >= gSet.nightStart || mins < gSet.nightEnd;
}

static uint8_t effectiveBrightness(uint16_t minsOfDay) {
  return inNight(minsOfDay) ? gSet.briNight : gSet.briDay;
}

static void displayTick() {
  static uint32_t dispRetryAt = 0;
  if (dispRetryAt) {
    if ((int32_t)(millis() - dispRetryAt) < 0) return;   // 总线出错后退避 1s 再试
    dispRetryAt = 0;
  }
  time_t now = time(nullptr);
  if ((int64_t)now < MIN_VALID_EPOCH) {
    uint8_t bri = gSet.briDay;
    if (!dispDashes || dispBri != (int)bri) {
      if (dispBri != (int)bri) { gDisplay.setBrightness(bri); dispBri = bri; }
      uint32_t f0 = gDisplay.ackFail();
      gDisplay.showDashes();
      if (gDisplay.ackFail() != f0) { dispRetryAt = millis() + 1000; dispDashes = false; }
      else dispDashes = true;
      dispValid = false;
      dispH = -1;
    }
    return;
  }

  int64_t local = (int64_t)now + (int64_t)gSet.tzMin * 60;
  time_t lt = (time_t)local;
  struct tm tmv;
  gmtime_r(&lt, &tmv);
  int h = tmv.tm_hour;
  int m = tmv.tm_min;
  int s = tmv.tm_sec;

  bool colon = gSet.colonBlink ? ((s & 1) == 0) : true;
  uint8_t bri = effectiveBrightness((uint16_t)(h * 60 + m));

  if ((int)bri != dispBri) {
    gDisplay.setBrightness(bri);
    dispBri = bri;
  }
  if (!dispValid || dispDashes || h != dispH || m != dispM || colon != dispColon) {
    uint32_t f0 = gDisplay.ackFail();
    gDisplay.showTime((uint8_t)h, (uint8_t)m, colon);
    dispH = h;
    dispM = m;
    dispColon = colon;
    dispDashes = false;
    if (gDisplay.ackFail() != f0) {
      // 写屏过程中有字节不应答（接触不良/拔线）：标记无效，1 秒后整屏重写；
      // 接线恢复后无需重启即可自动点亮
      dispValid = false;
      dispRetryAt = millis() + 1000;
    } else {
      dispValid = true;
    }
  }
}

// ---------------------------------------------------------------- DS3231 周期校准
static void rtcTick(bool force) {
  if (!force && (uint32_t)(millis() - lastRtcTick) < RTC_SYNC_PERIOD_MS) return;
  lastRtcTick = millis();

  if (!gRtc.present()) {
    rtcPresent = gRtc.detect();
    if (!rtcPresent) { rtcValid = false; return; }
  }
  rtcPresent = true;

  RtcTime t;
  if (!gRtc.read(t)) {
    rtcPresent = false;
    rtcValid = false;
    return;
  }
  rtcTemp = gRtc.readTemp();
  rtcValid = t.valid;

  time_t sys = time(nullptr);
  if (t.valid) {
    int64_t rt = Ds3231::toUnix(t);
    int64_t diff = rt - (int64_t)sys;
    if (diff >= 1 || diff <= -1) {
      Serial.printf("[RTC] adjust system clock by %+lld s\n", (long long)diff);
      applyTimeUtc(rt);
    }
  } else if ((int64_t)sys >= MIN_VALID_EPOCH) {
    // 系统时间有效而 RTC 无效（纽扣电池失效 / OSF 置位）：回写修复
    if (gRtc.writeUtc((int64_t)sys)) {
      rtcValid = true;
      Serial.println("[RTC] restored from system time");
    }
  }
}

static void onNtpSynced(int64_t utcSec, float offMs, float delayMs, const char* srv) {
  (void)offMs;
  (void)delayMs;
  (void)srv;
  bool ok = false;
  if (!gRtc.present()) rtcPresent = gRtc.detect();
  if (gRtc.present()) ok = gRtc.writeUtc(utcSec);
  if (ok) rtcValid = true;
  nlog("NTP synced via %s, RTC write %s", srv, ok ? "ok" : "fail");
  lastRtcTick = millis();
  displayInvalidate();

  // 对时成功：清失败计数，按休眠规则排下一次对时窗口；当前窗口保持到 deadline（活跃自动延长）
  syncFailCount = 0;
  scheduleNextSyncWindow();
}

// ---------------------------------------------------------------- 配网 / 联网 / 节能窗口
static const char* winName(WifiWindow w) {
  switch (w) {
    case WIN_BOOT:    return "boot";
    case WIN_SYNC:    return "sync";
    case WIN_SERVICE: return "service";
    case WIN_HOLD:    return "hold";
    case WIN_PORTAL:  return "portal";
    default:          return "off";
  }
}

static const char* ruleName(uint8_t r) {
  switch (r) {
    case WIFI_RULE_ALWAYS:    return "always";
    case WIFI_RULE_HALF_HOUR: return "half_hour";
    case WIFI_RULE_HOURLY:    return "hourly";
    case WIFI_RULE_6H:        return "6h";
    case WIFI_RULE_DAILY:     return "daily";
    default:                  return "half_hour";
  }
}

// 到下一个校时边界的毫秒数：按本地时间（tzMin）对齐 :00 / :30 / 6h / 每日 03:00
static uint32_t syncDeltaMs(uint8_t rule) {
  uint32_t period = 1800;      // 秒
  uint32_t offset = 0;         // 边界相对本地 00:00 的偏移（秒）
  switch (rule) {
    case WIFI_RULE_HOURLY: period = 3600;  break;
    case WIFI_RULE_6H:     period = 21600; break;
    case WIFI_RULE_DAILY:  period = 86400; offset = 3 * 3600; break;
    case WIFI_RULE_HALF_HOUR:
    default:               period = 1800;  break;
  }
  time_t now = time(nullptr);
  if ((int64_t)now < MIN_VALID_EPOCH) return period * 1000UL;   // 时间无效：退化为周期等待
  int64_t local = (int64_t)now + (int64_t)gSet.tzMin * 60;
  int64_t sod = ((local % 86400) + 86400) % 86400;
  int64_t r = ((sod - (int64_t)offset) % (int64_t)period + (int64_t)period) % (int64_t)period;
  int64_t delta = (int64_t)period - r;
  if (delta < 1) delta = (int64_t)period;
  return (uint32_t)(delta * 1000LL);
}

static void scheduleNextSyncWindow() {
  if (gSet.wifiRule == WIFI_RULE_ALWAYS) { nextSyncAt = 0; return; }
  uint32_t ms = syncDeltaMs(gSet.wifiRule);
  nextSyncAt = millis() + ms;
  Serial.printf("[WIFI] rule=%s, next sync window in %us\n", ruleName(gSet.wifiRule), (unsigned)(ms / 1000UL));
}

static uint32_t windowDurationMs(WifiWindow w) {
  switch (w) {
    case WIN_HOLD: return WIFI_HOLD_MS;
    case WIN_BOOT: return (uint32_t)gSet.bootWinSec * 1000UL;   // 初始上电窗口：默认 180 s
    case WIN_SYNC:
    case WIN_SERVICE:
    default:       return (uint32_t)gSet.wifiWinSec * 1000UL;   // 每次校时窗口：默认 300 s
  }
}

static void onWifiEvent(WiFiEvent_t ev, WiFiEventInfo_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    nlog("STA associated with AP");
  } else if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    nlog("STA disconnected, reason=%d", (int)info.wifi_sta_disconnected.reason);
  }
}

static void onStaConnected() {
  nlog("WiFi connected SSID=%s IP=%s RSSI=%d", WiFi.SSID().c_str(), WiFi.localIP().toString().c_str(), (int)WiFi.RSSI());
  WiFi.setTxPower(WIFI_TX_POWER);            // STA 已启动后再设发射功率才有效
  WiFi.setSleep(true);                       // 窗口内保持关联时启用 modem sleep
  if (MDNS.begin(HOSTNAME)) {
    MDNS.addService("http", "tcp", 80);
    nlog("mDNS http://%s.local/", HOSTNAME);
  }
  connectTries = 0;
  gNtp.requestNow();                         // 每次窗口连上即校时一次
}

static void startStaConnect() {
  netMode = NET_CONNECTING;
  netModeSince = millis();
  WiFi.disconnect();
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(true);
  WiFi.begin(gSet.wifiSsid, gSet.wifiPass);
  Serial.printf("[NET] connecting to '%s' ...\n", gSet.wifiSsid);
}

static void enterPortal() {
  if (netMode == NET_PORTAL) return;
  netMode = NET_PORTAL;
  winKind = WIN_PORTAL;
  netModeSince = millis();
  windowDeadline = 0;
  httpSeen = false;
  WiFi.setSleep(false);                      // 配网热点不节能，保证 AP 响应
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(apSsidStr.c_str(), AP_PASSWORD);
  webStartPortal();
  Serial.printf("[NET] config AP '%s' (pass %s) at %s\n",
                apSsidStr.c_str(), AP_PASSWORD, WiFi.softAPIP().toString().c_str());
  // STA 已在 startStaConnect() / wifiOpenWindow() 中发起并会自行重试
}

static void exitPortal() {
  webStopPortal();
  WiFi.softAPdisconnect(true);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  netMode = NET_STA;
  netModeSince = millis();
  winKind = WIN_SERVICE;
  httpSeen = false;
  windowDeadline = millis() + windowDurationMs(WIN_SERVICE);
  lastStaRetry = millis();
  staUp = true;
  onStaConnected();
}

// 打开一个联网窗口：驱动保持已初始化（休眠时只 esp_wifi_stop），这里 esp_wifi_start 重新拉起射频再连接
static void wifiOpenWindow(WifiWindow kind) {
  if (netMode != NET_OFF) return;
  winKind = kind;
  netMode = NET_CONNECTING;
  netModeSince = millis();
  lastStaRetry = millis();
  staUp = false;
  httpSeen = false;
  connectTries = 1;
  windowDeadline = millis() + windowDurationMs(kind);
  if (kind == WIN_SYNC) syncWinCount++;
  wndOpenCount++;
  esp_err_t rc = esp_wifi_start();           // 不 deinit：保留 netif / 驱动配置，重开只需 start
  delay(20);                                 // 给 STA_START 事件一点时间落地
  bool tx = WiFi.setTxPower(WIFI_TX_POWER);
  WiFi.setSleep(true);
  wl_status_t b = WiFi.begin(gSet.wifiSsid, gSet.wifiPass);
  nlog("window=%s open (%us) start=%d tx=%d begin=%d", winName(kind),
       (unsigned)(windowDurationMs(kind) / 1000UL), (int)rc, tx ? 1 : 0, (int)b);
}

static void wifiPowerOff() {
  if (netMode == NET_OFF || netMode == NET_PORTAL) return;
  MDNS.end();
  esp_err_t rc = esp_wifi_stop();            // 停射频/MAC（不断开驱动、不销毁 netif），重开只 esp_wifi_start
  nlog("window=%s closed -> OFF (stop=%d)", winName(winKind), (int)rc);
  netMode = NET_OFF;
  winKind = WIN_OFF;
  staUp = false;
  connectTries = 0;
  offCount++;
  scheduleNextSyncWindow();                  // 按规则对齐下一个校时边界
}

static void netTick() {
  uint32_t now = millis();

  // 设置页修改 Wi-Fi 后的延迟重连
  if (wifiReconnectAt && (int32_t)(now - wifiReconnectAt) >= 0) {
    wifiReconnectAt = 0;
    if (netMode == NET_PORTAL) {
      Serial.printf("[NET] reconnect (portal) to '%s'\n", gSet.wifiSsid);
      WiFi.disconnect();
      WiFi.begin(gSet.wifiSsid, gSet.wifiPass);
    } else if (netMode == NET_OFF) {
      wifiOpenWindow(WIN_SERVICE);
    } else {
      startStaConnect();
    }
  }

  // ---- 状态转移 ----
  if (netMode == NET_CONNECTING) {
    if (WiFi.status() == WL_CONNECTED) {
      netMode = NET_STA;
      netModeSince = millis();
      staUp = true;
      onStaConnected();
    } else if ((uint32_t)(millis() - netModeSince) > WIFI_CONNECT_TIMEOUT_MS) {
      if (winKind == WIN_BOOT) {
        nlog("connect timeout in boot window, opening config AP");
        enterPortal();
      } else if (winKind != WIN_HOLD && connectTries < WIFI_CONNECT_TRIES) {
        connectTries++;
        netModeSince = millis();
        lastStaRetry = millis();
        wl_status_t b = WiFi.begin(gSet.wifiSsid, gSet.wifiPass);
        nlog("connect timeout, retry %u/%u begin=%d", (unsigned)connectTries, (unsigned)WIFI_CONNECT_TRIES, (int)b);
      } else {
        bool wasSync = (winKind == WIN_SYNC);
        nlog("window=%s connect timeout, giving up", winName(winKind));
        wndFailCount++;
        wifiPowerOff();
        if (wasSync) {
          syncFailCount++;
          uint32_t shift = syncFailCount > 4 ? 4 : (uint32_t)(syncFailCount - 1);
          uint32_t sec = 120UL << shift;                 // 2 / 4 / 8 / 16 / 30 分钟后重试
          nextSyncAt = millis() + sec * 1000UL;
          nlog("sync window failed x%u, retry in %us", (unsigned)syncFailCount, (unsigned)sec);
        }
      }
    }
  } else if (netMode == NET_STA) {
    if (WiFi.status() != WL_CONNECTED) {
      if (staUp) { staUp = false; lastStaRetry = millis(); Serial.println("[NET] WiFi lost"); }
      if ((uint32_t)(millis() - lastStaRetry) > WIFI_RETRY_INTERVAL_MS) {
        lastStaRetry = millis();
        Serial.println("[NET] WiFi reconnect attempt");
        WiFi.reconnect();
      }
    } else if (!staUp) {
      staUp = true;
      onStaConnected();
    }
    // 窗口因活跃保持打开时，到校时边界仍触发一次对时
    if (gSet.wifiRule != WIFI_RULE_ALWAYS && (int32_t)(millis() - nextSyncAt) >= 0) {
      scheduleNextSyncWindow();
      if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[WIFI] boundary reached while window active -> sync now");
        gNtp.requestNow();
      }
    }
  } else if (netMode == NET_PORTAL) {
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("[NET] STA connected while in portal, closing AP");
      exitPortal();
    }
  }

  // ---- OFF：按休眠规则到点开窗 ----
  if (netMode == NET_OFF) {
    if (gSet.wifiRule == WIFI_RULE_ALWAYS) {
      wifiOpenWindow(WIN_HOLD);                // 常在线（modem sleep）
    } else if ((int32_t)(millis() - nextSyncAt) >= 0) {
      wifiOpenWindow(WIN_SYNC);                // 每半点 / 整点 / 6h / 每日 校时窗口
    }
    return;
  }
  if (netMode == NET_PORTAL) return;

  // ---- 窗口计时 ----
  if (gSet.wifiRule == WIFI_RULE_ALWAYS) {
    windowDeadline = millis() + 3600000UL;     // 常在线：不自动关闭
  }
  if (httpSeen) {
    // 有网页访问（活跃）→ 截止时刻推到 最后访问 + idleSec，活跃期间不关闭
    uint32_t keep = lastHttpAt + (uint32_t)gSet.idleSec * 1000UL;
    if ((int32_t)(keep - windowDeadline) > 0) windowDeadline = keep;
  }
  if (otaBusy) windowDeadline = millis() + 30000UL;

  if ((int32_t)(millis() - windowDeadline) >= 0) {
    wifiPowerOff();
  }
}

// ---------------------------------------------------------------- 网页 API 实现
void appTriggerNtpSync() {
  gNtp.requestNow();
}

bool appSetTimeUtc(int64_t utcSec, String& err) {
  if (utcSec < MIN_VALID_EPOCH || utcSec > MAX_VALID_EPOCH) {
    err = "时间超出有效范围 (2024-2100)";
    return false;
  }
  applyTimeUtc(utcSec);
  bool rtcOk = false;
  if (!gRtc.present()) rtcPresent = gRtc.detect();
  if (gRtc.present()) {
    rtcOk = gRtc.writeUtc(utcSec);
    if (rtcOk) rtcValid = true;
  }
  lastRtcTick = millis();
  displayInvalidate();
  Serial.printf("[TIME] manual set UTC=%lld, DS3231 %s\n", (long long)utcSec, rtcOk ? "updated" : "not written");
  return true;
}

void appScheduleReboot(uint32_t delayMs) {
  rebootAt = millis() + delayMs;
  if (rebootAt == 0) rebootAt = 1;
}

void appScheduleWifiReconnect() {
  wifiReconnectAt = millis() + 800;      // 留时间把 HTTP 响应发完
  if (wifiReconnectAt == 0) wifiReconnectAt = 1;
}

// ---------------- Wi-Fi 节能窗口控制（web_server 调用） ----------------
void appWifiActivity() {
  lastHttpAt = millis();
  httpSeen = true;
}

bool appWifiHold(bool on) {
  if (on) {
    if (netMode == NET_OFF || netMode == NET_PORTAL) return false;
    winKind = WIN_HOLD;
    windowDeadline = millis() + WIFI_HOLD_MS;
    Serial.println("[WIFI] hold on (30 min)");
    return true;
  }
  if (netMode != NET_OFF && netMode != NET_PORTAL) {
    if (winKind == WIN_HOLD) winKind = WIN_SERVICE;
    windowDeadline = millis() + 800;
    Serial.println("[WIFI] hold off");
  }
  return true;
}

bool appWifiSleepNow(String& err) {
  if (gSet.wifiRule == WIFI_RULE_ALWAYS) { err = "当前休眠规则为常在线，请先选择其他规则"; return false; }
  if (netMode == NET_PORTAL) { err = "配网热点模式不能休眠 Wi-Fi"; return false; }
  if (netMode == NET_OFF) return true;
  httpSeen = false;                      // 忽略本次请求的保活，600ms 后发完响应即关
  if (winKind == WIN_HOLD) winKind = WIN_SERVICE;
  windowDeadline = millis() + 600;
  Serial.println("[WIFI] sleep now requested");
  return true;
}

void appSetOtaBusy(bool busy) {
  otaBusy = busy;
  if (netMode == NET_STA) WiFi.setSleep(!busy);   // 上传时关闭 modem sleep 保吞吐
  Serial.printf("[OTA] busy=%d\n", busy ? 1 : 0);
}

static bool validHost(const String& h) {
  if (h.length() == 0 || h.length() > 63) return false;
  for (unsigned i = 0; i < h.length(); i++) {
    char c = h[i];
    if (!(isalnum((unsigned char)c) || c == '.' || c == '-' || c == '_' || c == ':')) return false;
  }
  return true;
}

static bool truthy(const String& v) {
  return v == "1" || v == "true" || v == "on";
}

bool appApplySettingsArgs(const std::function<String(const char*)>& get, String& err) {
  ClockSettings n = gSet;

  // ---- Wi-Fi ----
  String ssid = get("ssid");
  ssid.trim();
  String pass = get("pass");
  if (ssid.length() == 0) { err = "Wi-Fi SSID 不能为空"; return false; }
  if (ssid.length() > 32) { err = "SSID 过长（最多 32 字节）"; return false; }
  if (pass.length() > 64) { err = "密码过长（最多 64 字节）"; return false; }

  bool wifiChanged = false;
  if (ssid != String(gSet.wifiSsid)) { wifiChanged = true; strlcpy(n.wifiSsid, ssid.c_str(), sizeof(n.wifiSsid)); }
  if (pass.length() > 0) {
    if (pass != String(gSet.wifiPass)) { wifiChanged = true; strlcpy(n.wifiPass, pass.c_str(), sizeof(n.wifiPass)); }
  }

  // ---- 时区 ----
  String v = get("tzMin");
  if (v.length()) {
    int tz = v.toInt();
    if (tz < TZ_MIN_LIMIT || tz > TZ_MAX_LIMIT) { err = "时区超出范围 (UTC-12 ~ UTC+14)"; return false; }
    n.tzMin = (int16_t)tz;
  }

  // ---- NTP 服务器（从第 1 项起连续填写）----
  bool gap = false;
  for (int i = 0; i < NTP_MAX_SERVERS; i++) {
    String key = String("ntp") + String(i + 1);
    String h = get(key.c_str());
    h.trim();
    if (h.length() == 0) {
      if (i == 0) { err = "至少填写一台 NTP 服务器"; return false; }
      gap = true;
      n.ntp[i][0] = '\0';
    } else {
      if (gap) { err = "NTP 服务器请从第 1 项起连续填写"; return false; }
      if (!validHost(h)) { err = "第 " + String(i + 1) + " 台 NTP 服务器地址非法"; return false; }
      strlcpy(n.ntp[i], h.c_str(), sizeof(n.ntp[i]));
    }
  }

  // ---- 轮询间隔 ----
  v = get("pollSec");
  if (v.length()) {
    long p = v.toInt();
    if (p < (long)NTP_MIN_INTERVAL) p = NTP_MIN_INTERVAL;
    if (p > (long)NTP_MAX_INTERVAL) p = NTP_MAX_INTERVAL;
    n.pollSec = (uint32_t)p;
  }

  // ---- 显示 ----
  v = get("briDay");
  if (v.length()) { int b = v.toInt(); n.briDay = (uint8_t)(b < 0 ? 0 : (b > 7 ? 7 : b)); }
  v = get("briNight");
  if (v.length()) { int b = v.toInt(); n.briNight = (uint8_t)(b < 0 ? 0 : (b > 7 ? 7 : b)); }
  v = get("nightEn");
  if (v.length()) n.nightEn = truthy(v);
  v = get("nightStart");
  if (v.length()) { int t = parseHHMM(v); if (t < 0) { err = "夜间开始时间格式应为 HH:MM"; return false; } n.nightStart = (uint16_t)t; }
  v = get("nightEnd");
  if (v.length()) { int t = parseHHMM(v); if (t < 0) { err = "夜间结束时间格式应为 HH:MM"; return false; } n.nightEnd = (uint16_t)t; }
  v = get("colonBlink");
  if (v.length()) n.colonBlink = truthy(v);

  // ---- Wi-Fi 休眠规则（单选） ----
  v = get("wifiRule");
  if (v.length()) {
    long x = v.toInt();
    if (x < 0) x = 0;
    if (x > WIFI_RULE_MAX) x = WIFI_RULE_MAX;
    n.wifiRule = (uint8_t)x;
  }
  v = get("bootWinSec");
  if (v.length()) {
    long x = v.toInt();
    if (x < WIFI_WIN_MIN) x = WIFI_WIN_MIN;
    if (x > WIFI_WIN_MAX) x = WIFI_WIN_MAX;
    n.bootWinSec = (uint16_t)x;
  }
  v = get("wifiWinSec");
  if (v.length()) {
    long x = v.toInt();
    if (x < WIFI_WIN_MIN) x = WIFI_WIN_MIN;
    if (x > WIFI_WIN_MAX) x = WIFI_WIN_MAX;
    n.wifiWinSec = (uint16_t)x;
  }
  v = get("idleSec");
  if (v.length()) {
    long x = v.toInt();
    if (x < IDLE_MIN) x = IDLE_MIN;
    if (x > IDLE_MAX) x = IDLE_MAX;
    n.idleSec = (uint16_t)x;
  }

  // ---- 网页主题 / 强调色（NVS 保存，断电重启后网页自动读取） ----
  v = get("uiTheme");
  if (v.length()) {
    long x = v.toInt();
    if (x < 0) x = 0;
    if (x > UI_THEME_MAX) x = UI_THEME_MAX;
    n.uiTheme = (uint8_t)x;
  }
  v = get("uiAccent");
  if (v.length()) {
    long x = v.toInt();
    if (x < 0) x = 0;
    if (x > UI_ACCENT_MAX) x = UI_ACCENT_MAX;
    n.uiAccent = (uint8_t)x;
  }

  // ---- 提交 ----
  gSet = n;
  settingsSave(gSet);
  gNtp.updateSettings(gSet);
  displayInvalidate();
  Serial.printf("[CFG] saved: ssid='%s' tz=%d ntp1=%s poll=%us bri=%u/%u night=%d %s-%s colon=%d rule=%s boot=%u win=%u idle=%u\n",
                gSet.wifiSsid, (int)gSet.tzMin, gSet.ntp[0], (unsigned)gSet.pollSec,
                gSet.briDay, gSet.briNight, gSet.nightEn ? 1 : 0,
                formatHHMM(gSet.nightStart).c_str(), formatHHMM(gSet.nightEnd).c_str(),
                gSet.colonBlink ? 1 : 0, ruleName(gSet.wifiRule),
                (unsigned)gSet.bootWinSec, (unsigned)gSet.wifiWinSec, (unsigned)gSet.idleSec);
  // 重新排 Wi-Fi 休眠窗口
  scheduleNextSyncWindow();
  if (netMode != NET_OFF && netMode != NET_PORTAL) {
    if (gSet.wifiRule == WIFI_RULE_ALWAYS) {
      windowDeadline = millis() + 3600000UL;
    } else {
      if (winKind == WIN_HOLD) winKind = WIN_SERVICE;
      if (winKind != WIN_SYNC) windowDeadline = millis() + (uint32_t)gSet.idleSec * 1000UL;
    }
  }
  if (wifiChanged) appScheduleWifiReconnect();
  return true;
}

String appSettingsJson() {
  String j;
  j.reserve(512);
  j += "{";
  j += "\"ssid\":\"" + jsonEscape(String(gSet.wifiSsid)) + "\",";
  j += "\"passSet\":" + String(gSet.wifiPass[0] ? "true" : "false") + ",";
  j += "\"tzMin\":" + String(gSet.tzMin) + ",";
  j += "\"ntp\":[\"" + jsonEscape(String(gSet.ntp[0])) + "\",\"" + jsonEscape(String(gSet.ntp[1])) + "\",\"" +
       jsonEscape(String(gSet.ntp[2])) + "\",\"" + jsonEscape(String(gSet.ntp[3])) + "\"],";
  j += "\"pollSec\":" + String(gSet.pollSec) + ",";
  j += "\"briDay\":" + String(gSet.briDay) + ",";
  j += "\"briNight\":" + String(gSet.briNight) + ",";
  j += "\"nightEn\":" + String(gSet.nightEn ? "true" : "false") + ",";
  j += "\"nightStart\":\"" + formatHHMM(gSet.nightStart) + "\",";
  j += "\"nightEnd\":\"" + formatHHMM(gSet.nightEnd) + "\",";
  j += "\"colonBlink\":" + String(gSet.colonBlink ? "true" : "false") + ",";
  j += "\"wifiRule\":" + String((unsigned)gSet.wifiRule) + ",";
  j += "\"bootWinSec\":" + String((unsigned)gSet.bootWinSec) + ",";
  j += "\"wifiWinSec\":" + String((unsigned)gSet.wifiWinSec) + ",";
  j += "\"idleSec\":" + String((unsigned)gSet.idleSec) + ",";
  j += "\"uiTheme\":" + String((unsigned)gSet.uiTheme) + ",";
  j += "\"uiAccent\":" + String((unsigned)gSet.uiAccent);
  j += "}";
  return j;
}

// 网页主题 / 强调色单独保存（POST /api/ui 调用），不触发 Wi-Fi 窗口重排
bool appSetUi(uint8_t theme, uint8_t accent) {
  if (theme > UI_THEME_MAX) theme = UI_THEME_MAX;
  if (accent > UI_ACCENT_MAX) accent = UI_ACCENT_MAX;
  if (gSet.uiTheme == theme && gSet.uiAccent == accent) return true;
  gSet.uiTheme = theme;
  gSet.uiAccent = accent;
  settingsSave(gSet);
  Serial.printf("[CFG] ui saved: theme=%u accent=%u\n", (unsigned)theme, (unsigned)accent);
  return true;
}

static const char* resetReasonName() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:   return "上电重启";
    case ESP_RST_EXT:       return "外部复位";
    case ESP_RST_SW:        return "软件复位";
    case ESP_RST_PANIC:     return "异常复位 (Panic)";
    case ESP_RST_INT_WDT:   return "中断看门狗";
    case ESP_RST_TASK_WDT:  return "任务看门狗";
    case ESP_RST_WDT:       return "看门狗";
    case ESP_RST_DEEPSLEEP: return "深度休眠唤醒";
    case ESP_RST_BROWNOUT:  return "欠压复位";
    case ESP_RST_SDIO:      return "SDIO 复位";
    default:                return "未知";
  }
}

String appStatusJson() {
  time_t now = time(nullptr);
  bool valid = (int64_t)now >= MIN_VALID_EPOCH;
  bool connected = (WiFi.status() == WL_CONNECTED);

  String j;
  j.reserve(2200);
  j += "{";
  j += "\"fw\":\"" FW_VERSION "\",";
  j += "\"uptime\":" + String((uint32_t)(millis() / 1000UL)) + ",";
  const char* modeStr = (netMode == NET_STA) ? "sta"
                      : (netMode == NET_PORTAL ? "portal"
                      : (netMode == NET_OFF ? "off" : "connecting"));
  j += "\"mode\":\"" + String(modeStr) + "\",";
  j += "\"apSsid\":\"" + jsonEscape(apSsidStr) + "\",";
  j += "\"timeValid\":" + String(valid ? "true" : "false") + ",";
  j += "\"utc\":" + String((long long)now) + ",";
  j += "\"tzMin\":" + String(gSet.tzMin) + ",";
  j += "\"ui\":{\"theme\":" + String((unsigned)gSet.uiTheme) + ",\"accent\":" + String((unsigned)gSet.uiAccent) + "},";

  // RTC
  j += "\"rtc\":{\"present\":" + String(rtcPresent ? "true" : "false") +
       ",\"valid\":" + String(rtcValid ? "true" : "false") + ",\"temp\":";
  if (isnan(rtcTemp)) j += "null"; else j += String(rtcTemp, 2);
  j += "},";

  // Wi-Fi 节能状态
  const char* wstate = (netMode == NET_OFF) ? "off" : winName(winKind);
  int32_t sleepIn = -1;
  if (netMode != NET_OFF && netMode != NET_PORTAL) {
    int32_t d = (int32_t)(windowDeadline - millis());
    sleepIn = d > 0 ? d / 1000 : 0;
  }
  int32_t syncIn = 0;
  if (gSet.wifiRule != WIFI_RULE_ALWAYS) {
    int32_t d = (int32_t)(nextSyncAt - millis());
    syncIn = d > 0 ? d / 1000 : 0;
  }

  // Wi-Fi
  String ip = connected ? WiFi.localIP().toString()
                        : ((netMode == NET_PORTAL) ? WiFi.softAPIP().toString() : String(""));
  j += "\"wifi\":{\"connected\":" + String(connected ? "true" : "false") +
       ",\"ssid\":\"" + jsonEscape(connected ? WiFi.SSID() : String("")) + "\"" +
       ",\"ip\":\"" + ip + "\"" +
       ",\"rssi\":" + String(connected ? (int)WiFi.RSSI() : 0) +
       ",\"mac\":\"" + WiFi.macAddress() + "\"" +
       ",\"gw\":\"" + (connected ? WiFi.gatewayIP().toString() : String("")) + "\"" +
       ",\"dns\":\"" + (connected ? WiFi.dnsIP().toString() : String("")) + "\"" +
       ",\"chan\":" + String(connected ? (int)WiFi.channel() : 0) +
       ",\"bssid\":\"" + (connected ? WiFi.BSSIDstr() : String("")) + "\"" +
       ",\"state\":\"" + String(wstate) + "\"" +
       ",\"rule\":" + String((unsigned)gSet.wifiRule) +
       ",\"ruleName\":\"" + String(ruleName(gSet.wifiRule)) + "\"" +
       ",\"sleepIn\":" + String((long)sleepIn) +
       ",\"nextSyncIn\":" + String((long)syncIn) +
       ",\"wndOpen\":" + String((unsigned long)wndOpenCount) +
       ",\"wndFail\":" + String((unsigned long)wndFailCount) + "},";

  // NTP
  int32_t nextIn = syncIn;
  String srv = "-";
  if (gNtp.lastServerIdx() >= 0 && gNtp.lastServerIdx() < gNtp.serverCount()) {
    srv = gNtp.stat(gNtp.lastServerIdx()).host;
  }
  j += "\"ntp\":{";
  j += "\"busy\":" + String(gNtp.busy() ? "true" : "false") + ",";
  j += "\"synced\":" + String(gNtp.hasSynced() ? "true" : "false") + ",";
  j += "\"server\":\"" + jsonEscape(srv) + "\",";
  j += "\"lastSync\":" + String((long long)gNtp.lastSyncUtc()) + ",";
  j += "\"ageSec\":" + String(gNtp.hasSynced() ? (long long)((int64_t)now - gNtp.lastSyncUtc()) : -1) + ",";
  j += "\"offsetMs\":" + String(gNtp.lastOffsetMs(), 2) + ",";
  j += "\"delayMs\":" + String(gNtp.lastDelayMs(), 2) + ",";
  j += "\"interval\":" + String(gNtp.pollSec()) + ",";
  j += "\"nextIn\":" + String(nextIn) + ",";
  j += "\"failStreak\":" + String(gNtp.failStreak()) + "},";

  // 每台服务器统计
  j += "\"servers\":[";
  for (int i = 0; i < gNtp.serverCount(); i++) {
    const NtpServerStat& st = gNtp.stat(i);
    if (i) j += ",";
    j += "{\"host\":\"" + jsonEscape(String(st.host)) + "\",\"ok\":" + String(st.ok) + ",\"fail\":" + String(st.fail) +
         ",\"lastSync\":" + String((long long)st.lastSyncUtc) +
         ",\"offsetMs\":" + String(st.lastOffsetMs, 2) + ",\"delayMs\":" + String(st.lastDelayMs, 2) + "}";
  }
  j += "],";

  // 显示（含当前生效亮度）
  uint8_t briNow = gSet.briDay;
  if (valid) {
    int64_t local = (int64_t)now + (int64_t)gSet.tzMin * 60;
    uint16_t mins = (uint16_t)((local % 86400 + 86400) % 86400 / 60);
    briNow = effectiveBrightness(mins);
  }
  j += "\"display\":{\"briDay\":" + String(gSet.briDay) + ",\"briNight\":" + String(gSet.briNight) +
       ",\"briNow\":" + String(briNow) +
       ",\"nightEn\":" + String(gSet.nightEn ? "true" : "false") +
       ",\"nightStart\":" + String(gSet.nightStart) + ",\"nightEnd\":" + String(gSet.nightEnd) +
       ",\"colonBlink\":" + String(gSet.colonBlink ? "true" : "false") +
       ",\"ackOk\":" + String((uint32_t)gDisplay.ackOk()) +
       ",\"ackFail\":" + String((uint32_t)gDisplay.ackFail()) + "},";

  // 系统 / 芯片 / 内存 / 启动信息（设备信息页）
  char chipIdBuf[16];
  snprintf(chipIdBuf, sizeof(chipIdBuf), "%012llX", (unsigned long long)ESP.getEfuseMac());
  const esp_partition_t* runPart = esp_ota_get_running_partition();
  uint32_t totalHeap = ESP.getHeapSize();
  uint32_t freeHeap = ESP.getFreeHeap();
  uint32_t minHeap = ESP.getMinFreeHeap();
  uint32_t maxAlloc = ESP.getMaxAllocHeap();
  j += "\"sys\":{";
  j += "\"chip\":\"" + String(ESP.getChipModel()) + "\",";
  j += "\"rev\":" + String((int)ESP.getChipRevision()) + ",";
  j += "\"cpuMhz\":" + String((uint32_t)ESP.getCpuFreqMHz()) + ",";
  j += "\"flashMB\":" + String((uint32_t)(ESP.getFlashChipSize() / (1024UL * 1024UL))) + ",";
  j += "\"chipId\":\"" + String(chipIdBuf) + "\",";
  j += "\"sdk\":\"" + jsonEscape(String(ESP.getSdkVersion())) + "\",";
  j += "\"built\":\"" __DATE__ " " __TIME__ "\",";
  j += "\"reset\":\"" + jsonEscape(String(resetReasonName())) + "\",";
  j += "\"otaSlot\":\"" + String(runPart ? runPart->label : "?") + "\",";
  j += "\"heapTotal\":" + String(totalHeap / 1024) + ",";
  j += "\"heapFree\":" + String(freeHeap / 1024) + ",";
  j += "\"heapMin\":" + String(minHeap / 1024) + ",";
  j += "\"heapMaxBlk\":" + String(maxAlloc / 1024) + ",";
  j += "\"sketchKB\":" + String((uint32_t)(ESP.getSketchSize() / 1024)) + ",";
  j += "\"sketchFreeKB\":" + String((uint32_t)(ESP.getFreeSketchSpace() / 1024));
  j += "}";
  j += "}";
  return j;
}

// ---------------------------------------------------------------- Arduino 入口
void setup() {
  Serial.begin(115200);
  uint32_t t0 = millis();
  while (!Serial && (uint32_t)(millis() - t0) < 1500) delay(10);
  delay(100);

  Serial.println();
  Serial.println("================================================");
  Serial.println("  LED Clock  |  ESP32-C3 + DS3231 + TM1637");
  Serial.println("  FW " FW_VERSION "  built " __DATE__ " " __TIME__);
  Serial.println("================================================");

  settingsLoad(gSet);

  // 数码管
  gDisplay.begin(TM_CLK, TM_DIO);
  gDisplay.setBrightness(gSet.briDay);
  gDisplay.showDashes();
  Serial.printf("[DISP] TM1637 cmd ack: ok=%u fail=%u (CLK=%d DIO=%d)\n",
                (unsigned)gDisplay.ackOk(), (unsigned)gDisplay.ackFail(), TM_CLK, TM_DIO);
  dispDashes = true;
  dispValid = false;
  dispBri = gSet.briDay;

  // I2C + DS3231
  Wire.begin(CLOCK_SDA, CLOCK_SCL);
  Wire.setClock(100000);
  Wire.setTimeOut(50);

  rtcPresent = gRtc.detect();
  Serial.printf("[RTC] DS3231 %s (SDA=%d SCL=%d)\n", rtcPresent ? "found at 0x68" : "NOT found", CLOCK_SDA, CLOCK_SCL);
  if (rtcPresent) {
    RtcTime t;
    if (gRtc.read(t)) {
      rtcTemp = gRtc.readTemp();
      rtcValid = t.valid;
      if (t.valid) {
        int64_t rt = Ds3231::toUnix(t);
        applyTimeUtc(rt);
        Serial.printf("[RTC] time %04d-%02d-%02d %02d:%02d:%02d UTC -> system clock\n",
                      t.year, t.month, t.day, t.hour, t.minute, t.second);
      } else {
        Serial.println("[RTC] time invalid (OSF set or out of range), waiting for NTP");
      }
    }
  }
  lastRtcTick = millis();

  // NTP 客户端
  gNtp.onSynced = onNtpSynced;
  gNtp.begin(gSet);

  // Wi-Fi：必须先 WiFi.mode() 初始化协议栈，再 setHostname()/macAddress()，
  // 否则会触发 xQueueSemaphoreTake 断言崩溃
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.onEvent(onWifiEvent);
  WiFi.setHostname(HOSTNAME);
  WiFi.setAutoReconnect(true);
  WiFi.setSleep(true);
  WiFi.setTxPower(WIFI_TX_POWER);

  String mac = WiFi.macAddress();
  mac.replace(":", "");
  apSsidStr = String(AP_SSID_PREFIX) + mac.substring(mac.length() - 4);

  webBegin();

  // 初始上电/重启窗口：默认 180 s（可在设置里改），期间可访问网页；活跃则不关闭，到期后 Wi-Fi 关闭
  if (gSet.wifiSsid[0] != '\0') {
    winKind = WIN_BOOT;
    netMode = NET_CONNECTING;
    netModeSince = millis();
    lastStaRetry = millis();
    windowDeadline = millis() + (uint32_t)gSet.bootWinSec * 1000UL;
    WiFi.begin(gSet.wifiSsid, gSet.wifiPass);
    Serial.printf("[WIFI] boot window = %us, rule=%s\n", (unsigned)gSet.bootWinSec, ruleName(gSet.wifiRule));
  } else {
    Serial.println("[NET] no Wi-Fi credential saved, opening config AP");
    enterPortal();
  }
}

void loop() {
  webLoop();
  netTick();
  gNtp.loop(netMode == NET_STA && WiFi.status() == WL_CONNECTED);
  rtcTick(false);
  displayTick();

  if (rebootAt && (int32_t)(millis() - rebootAt) >= 0) {
    rebootAt = 0;
    Serial.println("[SYS] rebooting...");
    Serial.flush();
    delay(100);
    ESP.restart();
  }
  delay(5);
}