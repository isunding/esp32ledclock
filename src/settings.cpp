#include "settings.h"
#include <Preferences.h>

static const char* NVS_NS = "clock";
static const uint16_t SETTINGS_VERSION = 1;

static uint32_t clampU32(uint32_t v, uint32_t lo, uint32_t hi) {
  return v < lo ? lo : (v > hi ? hi : v);
}
static int16_t clampI16(int v, int lo, int hi) {
  return (int16_t)(v < lo ? lo : (v > hi ? hi : v));
}

void settingsDefaults(ClockSettings& s) {
  memset(&s, 0, sizeof(s));
  strlcpy(s.wifiSsid, DEFAULT_WIFI_SSID, sizeof(s.wifiSsid));
  strlcpy(s.wifiPass, DEFAULT_WIFI_PASS, sizeof(s.wifiPass));
  s.tzMin = 480;
  strlcpy(s.ntp[0], DEFAULT_NTP1, sizeof(s.ntp[0]));
  strlcpy(s.ntp[1], DEFAULT_NTP2, sizeof(s.ntp[1]));
  strlcpy(s.ntp[2], DEFAULT_NTP3, sizeof(s.ntp[2]));
  strlcpy(s.ntp[3], DEFAULT_NTP4, sizeof(s.ntp[3]));
  s.pollSec = DEFAULT_POLL_SEC;
  s.briDay = DEFAULT_BRI_DAY;
  s.briNight = DEFAULT_BRI_NIGHT;
  s.nightEn = DEFAULT_NIGHT_EN;
  s.nightStart = DEFAULT_NIGHT_START;
  s.nightEnd = DEFAULT_NIGHT_END;
  s.colonBlink = DEFAULT_COLON_BLINK;
  s.wifiRule = DEFAULT_WIFI_RULE;
  s.bootWinSec = DEFAULT_BOOT_WIN_SEC;
  s.wifiWinSec = DEFAULT_WIFI_WIN_SEC;
  s.idleSec = DEFAULT_IDLE_SEC;
  s.uiTheme = DEFAULT_UI_THEME;
  s.uiAccent = DEFAULT_UI_ACCENT;
}

void settingsLoad(ClockSettings& s) {
  settingsDefaults(s);
  Preferences p;
  if (!p.begin(NVS_NS, true)) return;              // 命名空间不存在：返回默认值
  if (!p.isKey("ver")) { p.end(); return; }        // 尚未保存过：返回默认值

  String tmp;
  tmp = p.getString("ssid", "");
  strlcpy(s.wifiSsid, tmp.c_str(), sizeof(s.wifiSsid));
  tmp = p.getString("pass", "");
  strlcpy(s.wifiPass, tmp.c_str(), sizeof(s.wifiPass));
  s.tzMin = clampI16(p.getShort("tz", s.tzMin), TZ_MIN_LIMIT, TZ_MAX_LIMIT);

  const char* keys[NTP_MAX_SERVERS] = {"ntp1", "ntp2", "ntp3", "ntp4"};
  for (int i = 0; i < NTP_MAX_SERVERS; i++) {
    tmp = p.getString(keys[i], s.ntp[i]);
    strlcpy(s.ntp[i], tmp.c_str(), sizeof(s.ntp[i]));
  }
  if (s.ntp[0][0] == '\0') strlcpy(s.ntp[0], DEFAULT_NTP1, sizeof(s.ntp[0]));  // 至少保证一台

  s.pollSec = clampU32(p.getUInt("poll", s.pollSec), NTP_MIN_INTERVAL, NTP_MAX_INTERVAL);
  s.briDay = (uint8_t)clampU32(p.getUChar("bri", s.briDay), 0, 7);
  s.briNight = (uint8_t)clampU32(p.getUChar("brin", s.briNight), 0, 7);
  s.nightEn = p.getBool("nen", s.nightEn);
  s.nightStart = (uint16_t)clampU32(p.getUShort("nst", s.nightStart), 0, 1439);
  s.nightEnd = (uint16_t)clampU32(p.getUShort("net", s.nightEnd), 0, 1439);
  s.colonBlink = p.getBool("colon", s.colonBlink);
  s.wifiRule = (uint8_t)clampU32(p.getUChar("wrule", s.wifiRule), 0, WIFI_RULE_MAX);
  s.bootWinSec = (uint16_t)clampU32(p.getUShort("bwin", s.bootWinSec), WIFI_WIN_MIN, WIFI_WIN_MAX);
  s.wifiWinSec = (uint16_t)clampU32(p.getUShort("wwin", s.wifiWinSec), WIFI_WIN_MIN, WIFI_WIN_MAX);
  s.idleSec = (uint16_t)clampU32(p.getUShort("widle", s.idleSec), IDLE_MIN, IDLE_MAX);
  s.uiTheme = (uint8_t)clampU32(p.getUChar("utheme", s.uiTheme), 0, UI_THEME_MAX);
  s.uiAccent = (uint8_t)clampU32(p.getUChar("uaccent", s.uiAccent), 0, UI_ACCENT_MAX);
  p.end();
}

void settingsSave(const ClockSettings& s) {
  Preferences p;
  if (!p.begin(NVS_NS, false)) return;
  p.putUShort("ver", SETTINGS_VERSION);
  p.putString("ssid", s.wifiSsid);
  p.putString("pass", s.wifiPass);
  p.putShort("tz", s.tzMin);
  const char* keys[NTP_MAX_SERVERS] = {"ntp1", "ntp2", "ntp3", "ntp4"};
  for (int i = 0; i < NTP_MAX_SERVERS; i++) p.putString(keys[i], s.ntp[i]);
  p.putUInt("poll", s.pollSec);
  p.putUChar("bri", s.briDay);
  p.putUChar("brin", s.briNight);
  p.putBool("nen", s.nightEn);
  p.putUShort("nst", s.nightStart);
  p.putUShort("net", s.nightEnd);
  p.putBool("colon", s.colonBlink);
  p.putUChar("wrule", s.wifiRule);
  p.putUShort("bwin", s.bootWinSec);
  p.putUShort("wwin", s.wifiWinSec);
  p.putUShort("widle", s.idleSec);
  p.putUChar("utheme", s.uiTheme);
  p.putUChar("uaccent", s.uiAccent);
  p.end();
}

int parseHHMM(const String& v) {
  int c = v.indexOf(':');
  if (c <= 0 || c >= (int)v.length() - 1) return -1;
  String hs = v.substring(0, c);
  String ms = v.substring(c + 1);
  for (unsigned i = 0; i < hs.length(); i++) if (!isDigit(hs[i])) return -1;
  for (unsigned i = 0; i < ms.length(); i++) if (!isDigit(ms[i])) return -1;
  int h = hs.toInt();
  int m = ms.toInt();
  if (h < 0 || h > 23 || m < 0 || m > 59) return -1;
  return h * 60 + m;
}

String formatHHMM(uint16_t minutes) {
  char buf[8];
  snprintf(buf, sizeof(buf), "%02u:%02u", (unsigned)(minutes / 60), (unsigned)(minutes % 60));
  return String(buf);
}