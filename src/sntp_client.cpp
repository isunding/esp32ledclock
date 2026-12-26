#include "sntp_client.h"
#include <sys/time.h>

static const int64_t NTP_UNIX_OFFSET_S  = 2208988800LL;
static const int64_t NTP_UNIX_OFFSET_US = NTP_UNIX_OFFSET_S * 1000000LL;
static const uint16_t NTP_PORT = 123;

static inline uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
static inline void putBe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}
static inline int64_t ntpNowUs() {
  struct timeval tv;
  gettimeofday(&tv, nullptr);
  return ((int64_t)tv.tv_sec + NTP_UNIX_OFFSET_S) * 1000000LL + (int64_t)tv.tv_usec;
}
static inline int64_t ntp64ToUs(const uint8_t* p) {
  uint32_t sec = be32(p);
  uint32_t frac = be32(p + 4);
  return (int64_t)sec * 1000000LL + (int64_t)(((uint64_t)frac * 1000000ULL) >> 32);
}

void SntpClient::begin(const ClockSettings& s) {
  memset(stats_, 0, sizeof(stats_));
  count_ = 0;
  updateSettings(s);
  nextAttemptMs_ = millis();       // 联网后尽快尝试第一次
}

void SntpClient::updateSettings(const ClockSettings& s) {
  uint32_t p = s.pollSec;
  if (p < NTP_MIN_INTERVAL) p = NTP_MIN_INTERVAL;
  if (p > NTP_MAX_INTERVAL) p = NTP_MAX_INTERVAL;
  pollSec_ = p;

  NtpServerStat old[NTP_MAX_SERVERS];
  memcpy(old, stats_, sizeof(old));

  int n = 0;
  memset(stats_, 0, sizeof(stats_));
  for (int i = 0; i < NTP_MAX_SERVERS; i++) {
    if (s.ntp[i][0] == '\0') break;                 // 空位之后全部忽略（服务器连续排列）
    strlcpy(stats_[n].host, s.ntp[i], sizeof(stats_[n].host));
    // 同一台服务器保留历史统计
    for (int j = 0; j < NTP_MAX_SERVERS; j++) {
      if (old[j].host[0] != '\0' && strcmp(old[j].host, stats_[n].host) == 0) {
        stats_[n].ok = old[j].ok;
        stats_[n].fail = old[j].fail;
        stats_[n].lastSyncUtc = old[j].lastSyncUtc;
        stats_[n].lastOffsetMs = old[j].lastOffsetMs;
        stats_[n].lastDelayMs = old[j].lastDelayMs;
        break;
      }
    }
    n++;
  }
  count_ = n;
  if (curIdx_ >= count_) curIdx_ = 0;
}

void SntpClient::requestNow() {
  if (active_) return;                              // 正在对时则忽略
  failStreak_ = 0;
  curIdx_ = 0;
  nextAttemptMs_ = millis();
}

void SntpClient::loop(bool wifiConnected) {
  if (!wifiConnected) {
    if (active_) {
      udp_.stop();
      active_ = false;
    }
    nextAttemptMs_ = millis();                     // 联网恢复后立刻对时
    return;
  }
  if (count_ == 0) return;

  if (active_) {
    int n = udp_.parsePacket();
    if (n > 0) {
      int64_t t4 = ntpNowUs();                     // 收到报文的第一时刻
      uint8_t rep[48];
      int len = udp_.read(rep, sizeof(rep));
      if (processReply(rep, len, t4)) {
        return;                                    // 成功，状态已在 processReply 中更新
      }
      // 无效报文：忽略，继续等到超时
    }
    if ((int32_t)(millis() - deadlineMs_) >= 0) {
      handleFailure("timeout");
    }
    return;
  }

  if ((int32_t)(millis() - nextAttemptMs_) >= 0) {
    sendRequest();
  }
}

void SntpClient::sendRequest() {
  if (curIdx_ < 0 || curIdx_ >= count_) curIdx_ = 0;
  const char* host = stats_[curIdx_].host;

  if (!udp_.begin(0)) {
    handleFailure("udp begin failed");
    return;
  }

  uint8_t pkt[48];
  memset(pkt, 0, sizeof(pkt));
  pkt[0] = 0x23;                    // LI=0, VN=4, Mode=3 (client)

  int64_t t1 = ntpNowUs();
  putBe32(pkt + 40, (uint32_t)((uint64_t)t1 >> 32));
  putBe32(pkt + 44, (uint32_t)((uint64_t)t1 & 0xFFFFFFFFULL));
  memcpy(txStamp_, pkt + 40, 8);
  sendNtpUs_ = t1;

  // 字面 IP（如 10.0.0.36）直接走 IPAddress；若交给 DNS 解析在 ESP32 上可能失败
  IPAddress ip;
  if (ip.fromString(host)) {
    udp_.beginPacket(ip, NTP_PORT);
  } else {
    udp_.beginPacket(host, NTP_PORT);
  }
  size_t wr = udp_.write(pkt, sizeof(pkt));
  if (wr != sizeof(pkt) || udp_.endPacket() != 1) {
    udp_.stop();
    handleFailure("send failed");
    return;
  }
  active_ = true;
  deadlineMs_ = millis() + NTP_TIMEOUT_MS;
}

bool SntpClient::processReply(const uint8_t* rep, int len, int64_t t4) {
  if (len < 48) return false;

  uint8_t li      = rep[0] >> 6;
  uint8_t mode    = rep[0] & 0x07;
  uint8_t stratum = rep[1];
  if (mode != 4) return false;
  if (li == 3) return false;                       // 服务器未同步（alarm）
  if (stratum == 0) return false;                  // Kiss-o'-Death
  if (stratum > 15) return false;
  if (memcmp(rep + 24, txStamp_, 8) != 0) return false;   // originate 必须等于发出去的发送时间戳

  int64_t t1 = sendNtpUs_;
  int64_t t2 = ntp64ToUs(rep + 32);                // 服务器接收时刻
  int64_t t3 = ntp64ToUs(rep + 40);                // 服务器发送时刻
  if (t2 == 0 || t3 == 0) return false;

  int64_t offsetUs = ((t2 - t1) + (t3 - t4)) / 2;
  int64_t delayUs  = (t4 - t1) - (t3 - t2);
  if (delayUs < 0) delayUs = 0;

  int64_t unixUs  = t4 + offsetUs - NTP_UNIX_OFFSET_US;
  int64_t unixSec = unixUs / 1000000LL;
  if (unixSec < MIN_VALID_EPOCH || unixSec > MAX_VALID_EPOCH) return false;

  struct timeval tv;
  tv.tv_sec  = (time_t)unixSec;
  tv.tv_usec = (suseconds_t)(unixUs % 1000000LL);
  if (settimeofday(&tv, nullptr) != 0) return false;

  udp_.stop();
  active_ = false;

  float offMs = (float)offsetUs / 1000.0f;
  float dlyMs = (float)delayUs / 1000.0f;

  int idx = curIdx_;
  NtpServerStat& st = stats_[idx];
  st.ok++;
  st.lastSyncUtc = unixSec;
  st.lastOffsetMs = offMs;
  st.lastDelayMs = dlyMs;

  lastSyncUtc_ = unixSec;
  lastOffsetMs_ = offMs;
  lastDelayMs_ = dlyMs;
  lastServerIdx_ = idx;

  failStreak_ = 0;
  curIdx_ = 0;                                     // 下一轮从优先级最高的服务器开始
  nextAttemptMs_ = millis() + pollSec_ * 1000UL;

  Serial.printf("[NTP] synced via %s  offset=%.2fms  delay=%.2fms  stratum=%u  utc=%lld\n",
                st.host, offMs, dlyMs, (unsigned)stratum, (long long)unixSec);

  if (onSynced) onSynced(unixSec, offMs, dlyMs, st.host);
  return true;
}

void SntpClient::handleFailure(const char* why) {
  const char* host = (curIdx_ >= 0 && curIdx_ < count_) ? stats_[curIdx_].host : "?";
  if (curIdx_ >= 0 && curIdx_ < count_) stats_[curIdx_].fail++;
  Serial.printf("[NTP] %s failed: %s\n", host, why);

  udp_.stop();
  active_ = false;

  curIdx_++;
  if (curIdx_ < count_) {
    nextAttemptMs_ = millis() + NTP_FAILOVER_DELAY_MS;   // 换下一台服务器再试
  } else {
    curIdx_ = 0;
    failStreak_++;
    uint32_t shift = failStreak_ - 1;
    if (shift > 4) shift = 4;                            // 30,60,120,240,480 封顶
    uint32_t delayS = NTP_BACKOFF_BASE_S << shift;
    if (delayS > pollSec_) delayS = pollSec_;
    if (delayS < 5) delayS = 5;
    nextAttemptMs_ = millis() + delayS * 1000UL;
    Serial.printf("[NTP] all servers failed, retry in %us\n", (unsigned)delayS);
  }
}