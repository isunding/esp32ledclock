#pragma once
#include "config.h"

// DS3231 寄存器中的时间（本固件约定存 UTC）
struct RtcTime {
  int year;    // 四位年份
  int month;   // 1..12
  int day;     // 1..31
  int hour;    // 0..23
  int minute;  // 0..59
  int second;  // 0..59
  bool valid;  // OSF==0 且字段合理
};

class Ds3231 {
 public:
  // 探测芯片是否存在（地址 0x68）
  bool detect();
  bool present() const { return present_; }

  // 读时间；OSF==1（掉电丢时）或字段非法时返回的 valid=false
  bool read(RtcTime& t);

  // 把 UTC 秒写入 DS3231 并清除 OSF
  bool writeUtc(int64_t utcSec);

  // 读温度（°C，0.25 分辨率）
  float readTemp();

  // 寄存器 0x0F 状态字
  bool readStatus(uint8_t& status);
  bool clearOSF();

  static int64_t toUnix(const RtcTime& t);

 private:
  bool present_ = false;
};