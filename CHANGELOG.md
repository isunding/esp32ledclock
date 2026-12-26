# Changelog

Notable changes to the ESP32 LED Clock firmware and documentation. Versions match `FW_VERSION` in `src/config.h`. Format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/).

English | [简体中文](CHANGELOG.zh-CN.md)

## [1.2.4] - 2026-12-26

First public snapshot of the repository. Earlier development was not tracked in this Git history.

### Added

- ESP32-C3 + DS3231 + TM1637 clock firmware with a single-threaded cooperative loop.
- Non-blocking SNTP client: up to 4 servers, ordered failover, 1.5 s timeout, exponential backoff, literal IP support, per-server statistics.
- DS3231 driver storing UTC, 60 s system clock calibration, OSF recovery, temperature readout.
- TM1637 driver with brightness 0–7, day/night dimming (cross-midnight supported), colon blink, ACK counters and automatic display recovery after wiring errors.
- Wi-Fi power-window state machine: always on, every 30 min, hourly, every 6 h, daily 03:00; boot window, sync window, activity keep-alive, hold 30 minutes, sleep now, failure backoff, config portal `LED-Clock-XXXX` with captive DNS.
- Web UI: clock (digital + local/UTC analog dials), time sync, settings, upgrade and device info pages; 2 s status polling; live RAM log; Wi-Fi scan.
- Theme (auto/light/dark) and accent color selection stored in NVS and injected into pages at request time.
- Web OTA over `POST /api/ota` with dual OTA partitions, progress bar and automatic reboot.
- Factory reset endpoint and NVS-persisted settings with range clamping.
- Mobile layout: two-row header, single-column forms on phones, 16 px inputs to prevent iOS zoom, stacked key/value rows, card-style NTP server table, bottom-sheet `?` hints, safe-area insets.
- Bilingual documentation: README, architecture, bill of materials and changelog (English / Simplified Chinese).
- PlatformIO pre-build script `tools/embed_web.py` to pack `web/*` into `src/web_page.h`; `tools/draw_pinout.py` and `tools/serial_log.py` helper scripts.

### Changed

- Web assets are embedded from `web/` at build time; `src/web_page.h` is generated and must not be edited by hand.
- Header markup replaced `.top-right` with `.top-actions`; pages now inject stored theme/accent attributes server-side.

### Security

- Removed hard-coded default Wi-Fi SSID and password from `src/config.h`. The repository builds with empty defaults; first boot or factory reset starts the config portal. Private defaults can be supplied through `build_flags` (`DEFAULT_WIFI_SSID`, `DEFAULT_WIFI_PASS`).

### Notes

- ArduinoOTA is not implemented; `pio run -e esp32c3ota` (`espota`) does not reach the device. Use the web upgrade page or HTTP `POST /api/ota`.
- No GPS receiver support in this firmware; time sources are NTP, DS3231 and manual input.
- The HTTP server has no authentication and runs on trusted LANs only; the config AP password is `clock1234`.