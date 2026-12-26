#include "web_server.h"
#include "app.h"
#include "web_page.h"
#include <WiFi.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <Update.h>

static WebServer server(80);
static DNSServer dns;
static bool routesRegistered = false;
static bool portalActive = false;

// OTA 上传状态
static bool    otaFailed = false;
static String  otaError;

static String argOrEmpty(const char* k) {
  return server.hasArg(k) ? server.arg(k) : String();
}

static void sendJsonError(int code, const String& err) {
  server.send(code, "application/json", "{\"ok\":false,\"err\":\"" + jsonEscape(err) + "\"}");
}

static void handleScan() {
  appWifiActivity();
  int n = WiFi.scanNetworks(false, true);   // 阻塞扫描，含隐藏 SSID，约 2~3 秒

  String seen[32];
  int    sRssi[32];
  bool   sEnc[32];
  int    cnt = 0;
  for (int i = 0; i < n; i++) {
    String ssid = WiFi.SSID(i);
    ssid.trim();
    if (ssid.length() == 0) continue;
    int rssi = WiFi.RSSI(i);
    bool enc = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    int found = -1;
    for (int k = 0; k < cnt; k++) {
      if (seen[k] == ssid) { found = k; break; }
    }
    if (found >= 0) {
      if (rssi > sRssi[found]) { sRssi[found] = rssi; sEnc[found] = enc; }
    } else if (cnt < 32) {
      seen[cnt] = ssid; sRssi[cnt] = rssi; sEnc[cnt] = enc; cnt++;
    }
  }
  WiFi.scanDelete();

  // 按信号强度降序，取前 20 个
  int idx[32];
  for (int i = 0; i < cnt; i++) idx[i] = i;
  for (int i = 1; i < cnt; i++) {
    int t = idx[i], j = i - 1;
    while (j >= 0 && sRssi[idx[j]] < sRssi[t]) { idx[j + 1] = idx[j]; j--; }
    idx[j + 1] = t;
  }

  String j = "{\"ok\":true,\"nets\":[";
  int shown = 0;
  for (int i = 0; i < cnt && shown < 20; i++, shown++) {
    int k = idx[i];
    if (shown) j += ",";
    j += "{\"ssid\":\"" + jsonEscape(seen[k]) + "\",\"rssi\":" + String(sRssi[k]) +
         ",\"enc\":" + String(sEnc[k] ? "true" : "false") + "}";
  }
  j += "]}";
  server.sendHeader("Cache-Control", "no-store");
  server.send(200, "application/json", j);
}

static void handleTime() {
  appWifiActivity();
  String s = argOrEmpty("utc");
  s.trim();
  if (s.length() == 0) { sendJsonError(400, "缺少 utc 参数"); return; }
  char* endp = nullptr;
  long long v = strtoll(s.c_str(), &endp, 10);
  if (endp == s.c_str() || *endp != '\0') { sendJsonError(400, "utc 格式错误"); return; }
  String err;
  if (!appSetTimeUtc((int64_t)v, err)) { sendJsonError(400, err); return; }
  server.send(200, "application/json", "{\"ok\":true}");
}

static void handleReset() {
  appWifiActivity();
  settingsDefaults(gSet);
  settingsSave(gSet);
  Serial.println("[CFG] factory reset, rebooting");
  server.send(200, "application/json", "{\"ok\":true}");
  appScheduleReboot(800);
}

// OTA：Web 上传固件 -> Update 写入备用 OTA 分区 -> 重启切换
static void handleOtaDone() {
  appSetOtaBusy(false);
  if (!otaFailed) {
    Serial.println("[OTA] upload finished, rebooting soon");
    server.send(200, "application/json", "{\"ok\":true,\"msg\":\"升级成功，设备即将重启\"}");
    appScheduleReboot(1500);
  } else {
    String err = otaError.length() ? otaError : String("unknown error");
    Serial.printf("[OTA] failed: %s\n", err.c_str());
    server.send(500, "application/json", "{\"ok\":false,\"msg\":\"升级失败: " + jsonEscape(err) + "\"}");
  }
}

static void handleOtaUpload() {
  HTTPUpload& up = server.upload();
  if (up.status == UPLOAD_FILE_START) {
    appWifiActivity();
    appSetOtaBusy(true);                     // 上传期间关闭 modem sleep，窗口不关
    otaFailed = false;
    otaError = "";
    Serial.printf("[OTA] start: %s (%u bytes)\n", up.filename.c_str(), (unsigned)up.totalSize);
    if (!Update.begin(UPDATE_SIZE_UNKNOWN)) {
      otaFailed = true;
      otaError = Update.errorString();
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!otaFailed) {
      if (Update.write(up.buf, up.currentSize) != up.currentSize) {
        otaFailed = true;
        otaError = Update.errorString();
      }
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (!otaFailed) {
      if (Update.end(true)) {
        Serial.printf("[OTA] written %u bytes\n", (unsigned)up.totalSize);
      } else {
        otaFailed = true;
        otaError = Update.errorString();
      }
    }
  } else if (up.status == UPLOAD_FILE_ABORTED) {
    Update.abort();
    appSetOtaBusy(false);
    otaFailed = true;
    otaError = "上传被中止";
  }
}

static void registerRoutes() {
  auto sendAsset = [](const char* ct, const char* body) {
    appWifiActivity();                       // 页面/静态资源请求同样视为活跃
    server.sendHeader("Cache-Control", "no-store");
    server.send_P(200, ct, body);
  };
  // 页面首屏直接注入芯片里保存的主题/强调色（NVS），不依赖浏览器 localStorage，切换页面不闪错色
  auto sendHtml = [](const char* body) {
    appWifiActivity();
    static const char* const ACC_IDS[UI_ACCENT_MAX + 1]   = {"blue","teal","green","purple","orange","rose","amber"};
    static const char* const ACC_NAMES[UI_ACCENT_MAX + 1] = {"蓝色","青色","绿色","紫色","橙色","玫红","琥珀"};
    static const char* const THM_NAMES[UI_THEME_MAX + 1]  = {"跟随系统","浅色","深色"};
    uint8_t a = gSet.uiAccent > UI_ACCENT_MAX ? UI_ACCENT_MAX : gSet.uiAccent;
    uint8_t t = gSet.uiTheme  > UI_THEME_MAX  ? UI_THEME_MAX  : gSet.uiTheme;
    String attrs = String("data-accent=\"") + ACC_IDS[a] + "\"";
    if (t == 1) attrs += " data-theme=\"light\"";
    else if (t == 2) attrs += " data-theme=\"dark\"";
    String html(body);
    html.replace("__UI_ATTR__", attrs);
    html.replace("__ACCENT_LABEL__", String("颜色：") + ACC_NAMES[a]);
    html.replace("__THEME_LABEL__", String("主题：") + THM_NAMES[t]);
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/html; charset=utf-8", html);
  };

  // 多页面：时钟 / 校时 / 设置 / 系统，共用 /style.css 与 /app.js
  server.on("/", HTTP_GET, [sendHtml]() { sendHtml(INDEX_HTML); });
  server.on("/index.html", HTTP_GET, [sendHtml]() { sendHtml(INDEX_HTML); });
  server.on("/time", HTTP_GET, [sendHtml]() { sendHtml(TIME_HTML); });
  server.on("/time.html", HTTP_GET, [sendHtml]() { sendHtml(TIME_HTML); });
  server.on("/settings", HTTP_GET, [sendHtml]() { sendHtml(SETTINGS_HTML); });
  server.on("/settings.html", HTTP_GET, [sendHtml]() { sendHtml(SETTINGS_HTML); });
  server.on("/upgrade", HTTP_GET, [sendHtml]() { sendHtml(UPGRADE_HTML); });
  server.on("/upgrade.html", HTTP_GET, [sendHtml]() { sendHtml(UPGRADE_HTML); });
  server.on("/device", HTTP_GET, [sendHtml]() { sendHtml(DEVICE_HTML); });
  server.on("/device.html", HTTP_GET, [sendHtml]() { sendHtml(DEVICE_HTML); });
  server.on("/system", HTTP_GET, [sendHtml]() { sendHtml(UPGRADE_HTML); });       // 兼容旧地址
  server.on("/system.html", HTTP_GET, [sendHtml]() { sendHtml(UPGRADE_HTML); });
  server.on("/style.css", HTTP_GET, [sendAsset]() { sendAsset("text/css; charset=utf-8", STYLE_CSS); });
  server.on("/app.js", HTTP_GET, [sendAsset]() { sendAsset("application/javascript; charset=utf-8", APP_JS); });

  server.on("/api/status", HTTP_GET, []() {
    appWifiActivity();                       // 页面 2 s 轮询即视为活跃，窗口不关
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", appStatusJson());
  });

  server.on("/api/settings", HTTP_GET, []() {
    appWifiActivity();
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "application/json", appSettingsJson());
  });

  server.on("/api/scan", HTTP_GET, handleScan);

  server.on("/api/logs", HTTP_GET, []() {
    appWifiActivity();
    server.sendHeader("Cache-Control", "no-store");
    server.send(200, "text/plain; charset=utf-8", appLogsText());
  });

  server.on("/api/settings", HTTP_POST, []() {
    appWifiActivity();
    auto getter = [](const char* k) -> String { return argOrEmpty(k); };
    String err;
    if (!appApplySettingsArgs(getter, err)) {
      sendJsonError(400, err);
      return;
    }
    server.send(200, "application/json", "{\"ok\":true,\"settings\":" + appSettingsJson() + "}");
  });

  server.on("/api/sync", HTTP_POST, []() {
    appWifiActivity();
    appTriggerNtpSync();
    server.send(200, "application/json", "{\"ok\":true}");
  });

  // Wi-Fi 节能窗口手动控制：POST /api/wifi  action=hold[&on=0|1] | action=sleep
  server.on("/api/wifi", HTTP_POST, []() {
    appWifiActivity();
    String action = server.hasArg("action") ? server.arg("action") : String();
    if (action == "hold") {
      bool on = !(server.hasArg("on") && (server.arg("on") == "0" || server.arg("on") == "false"));
      if (!appWifiHold(on)) { sendJsonError(409, "当前没有可用的 Wi-Fi 窗口"); return; }
      server.send(200, "application/json", "{\"ok\":true}");
    } else if (action == "sleep") {
      String err;
      if (!appWifiSleepNow(err)) { sendJsonError(409, err); return; }
      server.send(200, "application/json", "{\"ok\":true,\"msg\":\"Wi-Fi 即将休眠\"}");
    } else {
      sendJsonError(400, "未知 action");
    }
  });

  server.on("/api/time", HTTP_POST, handleTime);
  server.on("/api/reset", HTTP_POST, handleReset);

  // 网页主题 / 强调色 -> NVS（theme: 0 跟随系统 1 浅色 2 深色；accent: 0 蓝 … 6 琥珀）
  server.on("/api/ui", HTTP_POST, []() {
    appWifiActivity();
    uint8_t theme = gSet.uiTheme;
    uint8_t accent = gSet.uiAccent;
    if (server.hasArg("theme")) theme = (uint8_t)server.arg("theme").toInt();
    if (server.hasArg("accent")) accent = (uint8_t)server.arg("accent").toInt();
    appSetUi(theme, accent);
    server.send(200, "application/json", "{\"ok\":true}");
  });

  server.on("/api/ota", HTTP_POST, handleOtaDone, handleOtaUpload);

  server.onNotFound([]() {
    if (portalActive && server.method() == HTTP_GET) {
      // 强制门户：把各类探测请求重定向到配置页
      server.sendHeader("Location", "http://192.168.4.1/", true);
      server.send(302, "text/plain", "");
    } else {
      server.send(404, "text/plain", "Not Found");
    }
  });
}

void webBegin() {
  if (!routesRegistered) {
    registerRoutes();
    routesRegistered = true;
  }
  server.begin();
}

void webStartPortal() {
  dns.start(53, "*", WiFi.softAPIP());
  portalActive = true;
}

void webStopPortal() {
  dns.stop();
  portalActive = false;
}

bool webPortalActive() {
  return portalActive;
}

void webLoop() {
  server.handleClient();
  if (portalActive) dns.processNextRequest();
}