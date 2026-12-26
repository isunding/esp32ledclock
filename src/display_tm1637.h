#pragma once
#include "config.h"

// TM1637 4 位 7 段数码管驱动（两线位操作）
// 段码位：bit0=a, bit1=b, bit2=c, bit3=d, bit4=e, bit5=f, bit6=g, bit7=dp(冒号)
class Tm1637 {
 public:
  void begin(uint8_t clkPin, uint8_t dioPin);

  // 亮度 0..7，同时打开显示
  void setBrightness(uint8_t level);

  // 显示 "HH:MM"
  void showTime(uint8_t hour, uint8_t minute, bool colonOn);

  // 显示 "--:--"（时间未校准）
  void showDashes();

  // 显示任意 4 位原始段码
  void showRaw(const uint8_t digits[4]);

  void clear();

  // 诊断：累计 ACK 成功/失败字节数（正常通信时 fail 应为 0）
  uint32_t ackOk() const { return ackOk_; }
  uint32_t ackFail() const { return ackFail_; }

 private:
  void start();
  void stop();
  bool writeByte(uint8_t b);
  void writeCmd(uint8_t cmd);
  void writeData(const uint8_t* data, uint8_t n);

  uint8_t  clkPin_ = TM_CLK;
  uint8_t  dioPin_ = TM_DIO;
  uint8_t  level_ = 5;               // 当前亮度等级（每次刷新随数据一起重发显示控制命令）
  uint32_t ackOk_ = 0;
  uint32_t ackFail_ = 0;
};

extern const uint8_t TM_SEG_DIGITS[10];   // 0-9 段码
#define TM_SEG_DASH  0x40
#define TM_SEG_BLANK 0x00
#define TM_SEG_COLON 0x80