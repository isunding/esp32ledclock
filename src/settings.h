#pragma once
#include "config.h"

// 填默认值
void settingsDefaults(ClockSettings& s);

// 从 NVS 读取并做范围钳制；首次运行（无命名空间）时写入默认值
void settingsLoad(ClockSettings& s);

// 写回 NVS
void settingsSave(const ClockSettings& s);

// "HH:MM" -> 当天分钟数，失败返回 -1
int parseHHMM(const String& v);
String formatHHMM(uint16_t minutes);