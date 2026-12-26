# ESP32 LED Clock

An ESP32-C3 network clock built from an ESP32-C3 SuperMini, a DS3231 real-time clock and a TM1637 4-digit LED display. It keeps time from NTP, stores it in the RTC, serves a responsive web UI, supports Web OTA, and switches Wi-Fi off between scheduled sync windows.

English | [简体中文](README.zh-CN.md)

## Features

- **NTP time sync**: up to 4 NTP servers, tried in order; 1.5 s timeout per server; automatic failover with 30 s backoff steps (30/60/120/240/480 s, capped at the poll interval). Literal IP addresses are supported.
- **DS3231 RTC**: stores UTC. The system clock is re-aligned from the RTC once a minute; the RTC is rewritten after every NTP sync or manual time set. RTC temperature is shown in the UI.
- **TM1637 display**: `HH:MM`, blinking colon, brightness 0–7, day/night dimming with cross-midnight ranges, `--:--` before time is valid, and automatic recovery after bus errors without a reboot.
- **Wi-Fi power windows**: five rules (always on, every 30 min, every hour, every 6 h, daily at 03:00 local). Outside a window the Wi-Fi radio is stopped. Page access keeps the window open; the UI can hold the link for 30 minutes or sleep immediately.
- **Config portal**: when no Wi-Fi credentials are saved, or the initial connection fails, the device starts the `LED-Clock-XXXX` access point (password `clock1234`, captive DNS) for setup.
- **Web UI**: five pages (clock, time sync, settings, upgrade, device info), live digital and analog clocks, 2-second status polling, auto/light/dark theme, 7 accent colors, Chinese interface, mobile layout.
- **Web OTA and factory reset**: upload `firmware.bin` from the browser; configuration is stored in NVS.
- **Diagnostics**: 48-line RAM log ring buffer, per-server NTP statistics, chip/heap/network details.

## Hardware

| Part | Module | Qty | Notes |
| --- | --- | --- | --- |
| MCU + Wi-Fi | ESP32-C3 SuperMini (4 MB Flash, USB-C) | 1 | Main controller, 3.3 V logic |
| Real-time clock | DS3231 module (I2C, 0x68, with backup cell) | 1 | Powered from 3.3 V |
| Display | TM1637 4-digit 7-segment LED module | 1 | Powered from 5 V |

Full component list, module variants and power notes: [docs/BOM.md](docs/BOM.md).

### Wiring

| ESP32-C3 SuperMini | DS3231 | TM1637 |
| --- | --- | --- |
| 3V3 | VCC | — |
| 5V | — | VCC |
| GND | GND | GND |
| GPIO8 | SDA | — |
| GPIO9 | SCL | — |
| GPIO3 | — | CLK |
| GPIO4 | — | DIO |

- DS3231 VCC must be 3.3 V; do not connect it to 5 V.
- TM1637 VDD requires 5 V ±10% (4.5–5.5 V); below 4.5 V the chip may stop acknowledging.
- Module pull-ups are used: DS3231 boards pull up SDA/SCL, TM1637 boards pull up CLK/DIO with 10 kΩ. No extra resistors or LEDs are needed.
- Defaults live in `platformio.ini` (`build_flags`): `CLOCK_SDA=8`, `CLOCK_SCL=9`, `TM_CLK=3`, `TM_DIO=4`, `FW_VERSION="1.2.4"`.
- TM1637 pinout reference: [docs/TM1637_pinout.png](docs/TM1637_pinout.png).

## Build and Flash

Requirements: PlatformIO Core (or the PlatformIO IDE) and Python 3.9+.

```bash
# build
pio run -e esp32c3

# flash over USB (replace COMx with your port)
pio run -e esp32c3 -t upload --upload-port COMx
```

`tools/embed_web.py` runs as a PlatformIO pre-script and packs `web/*` (HTML, CSS, JS) into `src/web_page.h` before every build. Edit files under `web/`, not `web_page.h`.

The repository ships without Wi-Fi credentials. On first boot, or after **Factory reset**, the device starts the `LED-Clock-XXXX` access point (password `clock1234`). Connect to it and open `http://192.168.4.1/` to configure Wi-Fi, timezone and NTP. To compile private defaults, pass them as build flags instead of editing `config.h`:

```ini
build_flags =
    -D DEFAULT_WIFI_SSID=\"your-ssid\"
    -D DEFAULT_WIFI_PASS=\"your-password\"
```

## Web OTA

The firmware implements HTTP OTA (`POST /api/ota`, multipart field `firmware`), not ArduinoOTA/espota.

- Browser: open `/upgrade`, choose `.pio/build/esp32c3/firmware.bin`, click **Upload and upgrade**.
- Command line:

```bash
curl -F "firmware=@.pio/build/esp32c3/firmware.bin;filename=firmware.bin" http://<device-ip>/api/ota
```

The image is written to the inactive OTA slot and the device reboots automatically. If the scheduled Wi-Fi window is about to close, extend it first (`POST /api/wifi` with `action=hold&on=1`) or upload while the boot window is open. The `esp32c3ota` environment in `platformio.ini` uses `espota`; this firmware does not run an ArduinoOTA listener, so use the HTTP route above.

## Web UI

| Path | Page | Content |
| --- | --- | --- |
| `/` | Clock | Digital and analog clocks (local + UTC), network/RTC/NTP/uptime cards, quick actions, Wi-Fi sleep plan |
| `/time` | Time sync | Per-server NTP statistics, current sync state, manual time input |
| `/settings` | Settings | Wi-Fi scan and credentials, sleep rule and window lengths, 4 NTP servers, poll interval, timezone, display dimming, colon blink |
| `/upgrade` | Upgrade | Firmware upload with progress bar, current firmware info, factory reset |
| `/device` | Device info | Firmware, chip, flash, heap, display/driver counters, network, clock/NTP state, live log |

Header buttons switch the theme (auto / light / dark) and accent color (blue, teal, green, purple, orange, rose, amber). Both are stored in NVS.

## Wi-Fi Sleep Rules

| Value | Rule | Online window |
| --- | --- | --- |
| 0 | Always on | Never closes (modem sleep only, highest power draw) |
| 1 | Every half hour (default) | Local `:00` and `:30`, for `wifiWinSec` |
| 2 | Hourly | Local `:00` |
| 3 | Every 6 hours | Local 00:00 / 06:00 / 12:00 / 18:00 |
| 4 | Daily | Local 03:00 |

- After power-up or reset the device stays online for `bootWinSec` (default 180 s). If the initial connection still fails during this window, the config portal starts.
- Every HTTP request counts as activity: the close time is pushed to `last_request + idleSec` (default 60 s), so the clock stays online while a page is open.
- **Hold online 30 minutes** overrides the deadline; **Sleep now** closes Wi-Fi about 0.6 s after the response.
- A failed sync window is retried after 2, 4, 8, 16 and 32 minutes (exponential backoff).

## Default Settings

| Item | Default |
| --- | --- |
| Timezone | UTC+8 (480 min) |
| NTP servers | `ntp.aliyun.com`, `ntp.tencent.com`, `cn.pool.ntp.org`, empty |
| Poll interval | 3600 s (30–86400) |
| Brightness | Day 5, night 1 (0–7) |
| Night dimming | Enabled, 23:00 → 07:00 |
| Colon blink | On (1 Hz) |
| Sleep rule | 1 (every half hour) |
| Windows | Boot 180 s / sync 300 s / idle 60 s |
| Web UI | Theme follows system, accent blue |

## Project Layout

```
.
├── platformio.ini          PlatformIO environments and build flags
├── partitions.csv          NVS + dual OTA slots + coredump
├── src/
│   ├── main.cpp            Boot, time/display tick, Wi-Fi window state machine, settings API
│   ├── config.h            Pins, defaults, timeouts, limits
│   ├── settings.*          NVS persistence
│   ├── sntp_client.*       Non-blocking SNTP client with failover/backoff
│   ├── rtc_ds3231.*        DS3231 I2C driver (UTC storage, OSF handling, temperature)
│   ├── display_tm1637.*    TM1637 2-wire driver with ACK tracking and auto-recovery
│   ├── web_server.*        HTTP routes, status/settings JSON, OTA, captive portal DNS
│   └── web_page.h          Generated by tools/embed_web.py
├── web/                    HTML pages, style.css, app.js (edit here)
├── tools/
│   ├── embed_web.py        Pack web/* into src/web_page.h
│   ├── draw_pinout.py      Render docs/TM1637_pinout.png
│   └── serial_log.py       Reset board over USB and print boot diagnostics
├── docs/
│   ├── ARCHITECTURE.md     Firmware and web architecture
│   ├── BOM.md              Bill of materials
│   └── TM1637_pinout.png   TM1637 DIP20/SOP20 pinout
├── CHANGELOG.md
├── LICENSE                 MIT
└── README.md
```

## Documentation

- [Architecture](docs/ARCHITECTURE.md) — boot flow, main loop, time path, Wi-Fi window state machine, web server, storage and OTA.
- [Bill of Materials](docs/BOM.md) — parts, quantities, wiring notes and module variants.
- [Changelog](CHANGELOG.md)

## License

MIT. See [LICENSE](LICENSE).