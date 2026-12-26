#pragma once
#include "config.h"
#include <WiFiUdp.h>
#include <functional>

// 单台 NTP 服务器的累计统计
struct NtpServerStat {
  char     host[64];
  uint32_t ok;
  uint32_t fail;
  int64_t  lastSyncUtc;   // 最近一次成功时的 UTC 秒
  float    lastOffsetMs;
  float    lastDelayMs;
};

// 轻量 SNTP 客户端（RFC 4330/5905 客户端模式），非阻塞轮询：
//   - 按优先级依次尝试配置的服务器，失败自动切换下一台
//   - 全部失败进入指数退避 30s/60s/120s/240s/480s，封顶为轮询间隔
//   - 成功后校准系统时钟（settimeofday），并通过 onSynced 通知上层回写 DS3231
class SntpClient {
 public:
  using SyncCallback = std::function<void(int64_t utcSec, float offsetMs, float delayMs, const char* server)>;

  void begin(const ClockSettings& s);
  void updateSettings(const ClockSettings& s);

  // 主循环调用，非阻塞
  void loop(bool wifiConnected);

  // 请求立即对时（开机联网 / 网页“立即对时”）
  void requestNow();

  bool busy() const { return active_; }
  int  serverCount() const { return count_; }
  const NtpServerStat& stat(int i) const { return stats_[i]; }

  bool    hasSynced() const { return lastSyncUtc_ > 0; }
  int64_t lastSyncUtc() const { return lastSyncUtc_; }
  float   lastOffsetMs() const { return lastOffsetMs_; }
  float   lastDelayMs() const { return lastDelayMs_; }
  int     lastServerIdx() const { return lastServerIdx_; }
  uint32_t failStreak() const { return failStreak_; }
  uint32_t pollSec() const { return pollSec_; }

  // 距下一次尝试的毫秒数：正数=还有多久，<=0=即将/正在对时
  int32_t nextAttemptInMs() const { return (int32_t)(nextAttemptMs_ - millis()); }

  SyncCallback onSynced;

 private:
  void sendRequest();
  bool processReply(const uint8_t* rep, int len, int64_t t4NtpUs);
  void handleFailure(const char* why);

  WiFiUDP       udp_;
  NtpServerStat stats_[NTP_MAX_SERVERS];
  int           count_ = 0;
  uint32_t      pollSec_ = DEFAULT_POLL_SEC;

  bool     active_ = false;
  int      curIdx_ = 0;
  uint32_t deadlineMs_ = 0;
  int64_t  sendNtpUs_ = 0;
  uint8_t  txStamp_[8] = {0};

  uint32_t nextAttemptMs_ = 0;
  uint32_t failStreak_ = 0;

  int64_t lastSyncUtc_ = 0;
  float   lastOffsetMs_ = 0;
  float   lastDelayMs_ = 0;
  int     lastServerIdx_ = -1;
};