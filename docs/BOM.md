# Bill of Materials

Components for the ESP32-C3 LED clock. Only the three modules and eight jumper wires are required; no external resistors or LEDs are used.

English | [简体中文](BOM.zh-CN.md)

## Components

| # | Component | Recommended module / specification | Qty | Purpose and notes |
| --- | --- | --- | --- | --- |
| 1 | ESP32-C3 SuperMini board | ESP32-C3 (RISC-V, up to 160 MHz), 4 MB Flash, USB-C, 2.4 GHz Wi-Fi, 3.3 V logic | 1 | Main controller. The `5V` pin (USB VBUS) feeds the TM1637; the `3V3` pin feeds the DS3231. |
| 2 | DS3231 RTC module | I2C address `0x68`, TCXO, 24C32 EEPROM footprint (unused), backup cell holder | 1 | Keeps UTC time without USB power; sampled once a minute and rewritten after NTP sync. |
| 3 | TM1637 4-digit LED module | 4-digit 7-segment display, 4 pins (`VCC`, `GND`, `DIO`, `CLK`), 0.36" or 0.56", 5 V | 1 | Shows `HH:MM`; colon is the decimal point of digit 2. |
| 4 | Jumper wires | 2.54 mm female-to-female Dupont, 10–20 cm | 8 | Four for DS3231 (`VCC`, `GND`, `SDA`, `SCL`) and four for TM1637 (`VCC`, `GND`, `CLK`, `DIO`). |
| 5 | USB-C cable + 5 V supply | USB-C data cable, 5 V / 1 A adapter or USB port | 1 | Power and firmware upload. Wi-Fi transmit peaks plus LEDs are comfortably within 1 A. |
| 6 | Backup cell | CR2032 or LIR2032, depends on the RTC module | 1 | See the RTC module note below. |

## Pin Assignment

| Signal | ESP32-C3 SuperMini | Module |
| --- | --- | --- |
| RTC power | `3V3` | DS3231 `VCC` |
| RTC ground | `GND` | DS3231 `GND` |
| RTC data | `GPIO8` | DS3231 `SDA` |
| RTC clock | `GPIO9` | DS3231 `SCL` |
| Display power | `5V` | TM1637 `VCC` |
| Display ground | `GND` | TM1637 `GND` |
| Display clock | `GPIO3` | TM1637 `CLK` |
| Display data | `GPIO4` | TM1637 `DIO` |

Pin macros are set in `platformio.ini` (`CLOCK_SDA=8`, `CLOCK_SCL=9`, `TM_CLK=3`, `TM_DIO=4`). `src/config.h` has fallback values that only apply if the build flags are removed.

TM1637 package pinout (DIP20 / SOP20, top view): [TM1637_pinout.png](TM1637_pinout.png).

## Notes

- **DS3231 supply**: connect `VCC` to 3.3 V only. The I2C lines are pulled up on the module.
- **TM1637 supply**: the chip needs 4.5–5.5 V; at 3.3 V it will usually not acknowledge. Connect `VCC` to the board's `5V` pin. CLK and DIO are pulled up to VCC by 10 kΩ resistors on the module, so the 3.3 V GPIOs can drive them directly.
- **Backup cell**: many ZS-042-style boards include a trickle-charge circuit intended for a rechargeable LIR2032. Either fit a LIR2032, or remove the charging resistor before fitting a non-rechargeable CR2032.
- **Wiring**: keep the display leads short (under ~20 cm) and well seated. Loose contacts show up as NACKs in the device info page (`TM1637 通信 成功 / 失败`); the firmware re-sends the display control byte on every refresh and rewrites the screen after a failed transfer, so it recovers without a reboot once contact is restored.
- **Optional**: a 100 µF electrolytic capacitor across the display `VCC`/`GND` helps if brightness changes cause supply dips. An enclosure or perfboard is optional.
- **No extra parts**: no series resistors, pull-downs or status LEDs are required. The onboard LED of the SuperMini is not used by the firmware.

## Tools

- PlatformIO Core or PlatformIO IDE with an ESP32-C3 toolchain.
- USB-C cable for power and flashing; a multimeter is useful for checking 3.3 V and 5 V rails.
- Optional: soldering iron and pin headers if the modules ship without headers.