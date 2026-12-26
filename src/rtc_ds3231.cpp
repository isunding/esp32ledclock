#include "rtc_ds3231.h"
#include <Wire.h>

static const uint8_t DS3231_ADDR = 0x68;
static const uint8_t REG_TIME    = 0x00;
static const uint8_t REG_CTRL    = 0x0E;
static const uint8_t REG_STATUS  = 0x0F;
static const uint8_t REG_TEMP    = 0x11;

static inline uint8_t bcd2dec(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }
static inline uint8_t dec2bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }
static int daysInMonth(int y, int m) {
  static const int d[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m == 2 && isLeap(y)) return 29;
  return d[(m - 1) % 12];
}

static bool writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(DS3231_ADDR);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool readRegs(uint8_t reg, uint8_t* buf, uint8_t n) {
  Wire.beginTransmission(DS3231_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)DS3231_ADDR, (size_t)n) != n) return false;
  for (uint8_t i = 0; i < n; i++) buf[i] = Wire.read();
  return true;
}

bool Ds3231::detect() {
  Wire.beginTransmission(DS3231_ADDR);
  present_ = (Wire.endTransmission() == 0);
  return present_;
}

bool Ds3231::readStatus(uint8_t& status) {
  return readRegs(REG_STATUS, &status, 1);
}

bool Ds3231::clearOSF() {
  uint8_t st;
  if (!readStatus(st)) return false;
  st &= (uint8_t)~0x80;
  return writeReg(REG_STATUS, st);
}

bool Ds3231::read(RtcTime& t) {
  memset(&t, 0, sizeof(t));
  uint8_t b[7];
  if (!readRegs(REG_TIME, b, 7)) { present_ = false; return false; }
  present_ = true;

  t.second = bcd2dec(b[0] & 0x7F);
  t.minute = bcd2dec(b[1] & 0x7F);
  uint8_t hraw = b[2];
  if (hraw & 0x40) {                       // 12 小时模式
    int h12 = bcd2dec(hraw & 0x1F);
    bool pm  = hraw & 0x20;
    t.hour = (h12 % 12) + (pm ? 12 : 0);
  } else {
    t.hour = bcd2dec(hraw & 0x3F);
  }
  t.day    = bcd2dec(b[4] & 0x3F);
  t.month  = bcd2dec(b[5] & 0x1F);
  int year = bcd2dec(b[6]);
  if (b[5] & 0x80) year += 100;            // century 位
  t.year   = 2000 + year;

  bool fieldsOk = (t.year >= 2024 && t.year <= 2099) &&
                  (t.month >= 1 && t.month <= 12) &&
                  (t.day >= 1 && t.day <= daysInMonth(t.year, t.month)) &&
                  (t.hour < 24) && (t.minute < 60) && (t.second < 60);

  uint8_t st = 0;
  bool statusOk = readStatus(st);
  bool osf = statusOk ? (st & 0x80) != 0 : true;   // 读不到状态按无效处理
  t.valid = fieldsOk && !osf;
  return true;
}

bool Ds3231::writeUtc(int64_t utcSec) {
  if (utcSec < MIN_VALID_EPOCH || utcSec > MAX_VALID_EPOCH) return false;
  time_t tt = (time_t)utcSec;
  struct tm tmUtc;
  gmtime_r(&tt, &tmUtc);

  int year = tmUtc.tm_year + 1900;
  uint8_t centuryBit = (year >= 2100) ? 0x80 : 0x00;
  uint8_t weekday = (uint8_t)((tmUtc.tm_wday == 0 ? 7 : tmUtc.tm_wday));  // 1..7

  Wire.beginTransmission(DS3231_ADDR);
  Wire.write(REG_TIME);
  Wire.write(dec2bcd((uint8_t)tmUtc.tm_sec));
  Wire.write(dec2bcd((uint8_t)tmUtc.tm_min));
  Wire.write(dec2bcd((uint8_t)tmUtc.tm_hour));    // 24 小时模式（bit6=0）
  Wire.write(weekday);
  Wire.write(dec2bcd((uint8_t)tmUtc.tm_mday));
  Wire.write((uint8_t)(dec2bcd((uint8_t)(tmUtc.tm_mon + 1)) | centuryBit));
  Wire.write(dec2bcd((uint8_t)(year % 100)));
  if (Wire.endTransmission() != 0) return false;

  delay(5);
  return clearOSF();
}

float Ds3231::readTemp() {
  uint8_t b[2];
  if (!readRegs(REG_TEMP, b, 2)) return NAN;
  int8_t msb = (int8_t)b[0];
  float frac = (float)(b[1] >> 6) * 0.25f;
  return (float)msb + frac;
}

int64_t Ds3231::toUnix(const RtcTime& t) {
  // days_from_civil (Howard Hinnant)
  int y = t.year;
  unsigned m = (unsigned)t.month;
  unsigned d = (unsigned)t.day;
  y -= (m <= 2);
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = (unsigned)(y - era * 400);
  const unsigned doy = (153u * (m + (m > 2 ? -3u : 9u)) + 2u) / 5u + d - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  int64_t days = (int64_t)era * 146097LL + (int64_t)doe - 719468LL;
  return days * 86400LL + t.hour * 3600LL + t.minute * 60LL + t.second;
}