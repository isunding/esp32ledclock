#pragma once
#include "config.h"
#include "settings.h"
#include "rtc_ds3231.h"
#include "display_tm1637.h"
#include "sntp_client.h"
#include <functional>

extern ClockSettings gSet;
extern Ds3231        gRtc;
extern Tm1637        gDisplay;
extern SntpClient    gNtp;

// JSON 字符串转义（不含两侧引号）
String jsonEscape(const String& s);

// 轻量运行日志（RAM 环形缓冲，/api/logs 输出纯文本）
String appLogsText();

// 以下由 main.cpp 实现，供 web_server 调用
String appStatusJson();
String appSettingsJson();
// get(key) 返回表单值；缺失字段返回空串（数值字段空串表示保持原值）
bool   appApplySettingsArgs(const std::function<String(const char*)>& get, String& err);
void   appTriggerNtpSync();
bool   appSetTimeUtc(int64_t utcSec, String& err);
void   appScheduleReboot(uint32_t delayMs);
void   appScheduleWifiReconnect();

// Wi-Fi 节能窗口控制（web_server 调用）
void   appWifiActivity();                       // 任意 HTTP 请求：刷新活动时间戳，窗口自动保活
bool   appWifiHold(bool on);                    // 保持在线 30 分钟 / 取消
bool   appWifiSleepNow(String& err);            // 立即关闭 Wi-Fi（节能开启时有效）
void   appSetOtaBusy(bool busy);                // OTA 上传中：禁止休眠并关闭 modem sleep
bool   appSetUi(uint8_t theme, uint8_t accent); // 网页主题/强调色，写入 NVS