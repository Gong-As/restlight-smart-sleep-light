# RestLight — Smart Sleep Companion

> An ESP32-C3-based bedside smart sleep lamp with a non-blocking state machine, local web control, sensor logging and a rule-based sleep score. Full hardware (schematic, PCB, 3D enclosure) and a 31-entry debugging log included.

[中文文档](README_CN.md) · [Hardware docs](hardware/README.md) · [Troubleshooting log](DEBUG_LOG.md)

**RestLight** is a bedside sleep lamp built around the **ESP32-C3**, developed as a final-year project. Connect your phone to the lamp's Wi-Fi hotspot and use a browser to switch between sleep / wake / night-watch modes, set schedules, and review sleep scores and night-waking records. An onboard OLED shows time, date and current mode; a WS2812B strip animates each mode; a DFPlayer Mini plays sleep and wake audio; and a PIR sensor detects night waking and body movement.

> The repository is named `restlight-smart-sleep-light`; the firmware hotspot name and web title remain `RestLight`.

### Why this project stands out

- **Non-blocking firmware**: a `millis()`-driven state machine — no `delay()` anywhere, so the web server, sensors and LED animation stay responsive.
- **Hardware-software co-design**: schematic → 2-layer PCB (DRC clean, 0 vias) → 3D-printed enclosure → firmware → tested prototype.
- **Debug-driven development**: 29 documented failures, each written as symptom → isolation → root cause → fix → verification → lesson (see [DEBUG_LOG.md](DEBUG_LOG.md)).
- **Data persistence**: night-waking events and sleep statistics stored in NVS with a ring buffer and debounce, surviving power loss.

## Features

- **Three light modes + standby**
  - Sleep: warm-orange 4-second slow breathing, DFPlayer plays `0001.mp3`; auto-switches to night-watch after 5 minutes
  - Wake: warm-white chasing highlight along the strip, plays `0002.mp3`
  - Night: in night-watch mode, PIR detection triggers a soft-white 1.8-second breath for 5 seconds, then auto-off (20-second cooldown prevents re-triggering)
  - Standby: strip off
- **Scheduled switching**: DS3231 RTC keeps time; default 22:00 sleep / 07:00 wake, editable in the web console; `dayKey` prevents duplicate triggers on the same day
- **Power-on self-test**: soft green breath once at boot; green twice if the Wi-Fi AP starts, red three times on failure (no harsh blinking)
- **OLED display** (1.3" 128×64, SSD1315, U8g2): large time + seconds, date/weekday, time-of-day greeting, mode label and indicator bar, connection-count dot matrix
- **Embedded web console** (dark card UI, no external dependencies, no CDN):
  - Clock + date + greeting + one-click time sync
  - Schedule setup (sleep/wake hour:minute)
  - Sleep analysis: score ring, grade, three statistics (movement / waking / duration), hourly movement bar chart
  - Tonight's waking log: hourly bar chart of the last 12 hours (crosses midnight automatically)
  - Mode buttons: sleep / wake / night-watch / off
- **Sleep score (0–100)**: `100 − movement penalty (3 per 10, cap 40) − waking penalty (5 each, cap 25) − duration-deviation penalty (5 per 30 min outside 420–480 min, cap 35)`; grades: ≥85 excellent / ≥70 good / ≥55 fair / otherwise poor (duration not penalized while a session is active)
- **Power-loss-safe data**: waking log (ring buffer, max 60 entries, 30-second debounce) and sleep-session statistics stored in internal NVS flash, with reduced wear (60-second dirty-write flush)
- **Photoresistor reserved, not enabled (V1.0)**: the board routes the divider to GPIO1 (ADC1), but V1.0 firmware still reads `LDR_PIN = 5`; GPIO5 is ADC2 and exclusive with Wi-Fi, so AP-mode reads stay at 0 and night detection effectively runs on PIR alone (lux = 0 on the web page is expected, not a fault)

## Hardware design (PCB / schematic / enclosure)

Full documentation in [`hardware/`](hardware/):

| File | Description |
| --- | --- |
| [`hardware/README.md`](hardware/README.md) | Hardware overview, pin mapping, module sockets, power notes, known errata |
| [`hardware/schematic_P1.svg`](hardware/schematic_P1.svg) | Schematic (JLC EDA Pro P1, 11 components, V1.0) |
| [`hardware/pcb_layout.svg`](hardware/pcb_layout.svg) / [`hardware/pcb_top.png`](hardware/pcb_top.png) | PCB layout / top preview (V1.0) |
| [`hardware/assembly.png`](hardware/assembly.png) | Assembly guide: 9 module sockets, spec table, wiring |
| [`hardware/PARTS_AND_PINS.md`](hardware/PARTS_AND_PINS.md) | Component identities, per-pin nets, layout coordinates, silkscreen list |
| [`hardware/DESIGN_BRIEF.md`](hardware/DESIGN_BRIEF.md) | Design requirements, full netlist, iteration log |
| [`hardware/enclosure/`](hardware/enclosure/) | 3D-printable enclosure STL (top + base, with 3×18650 battery bay) |

- **Module-socket baseboard**: ESP32-C3 Super Mini (2×8 socket J1), DFPlayer Mini (two 1×8 sockets J2/J3, 600mil row spacing), 1.3" I²C OLED (U2, 4P), DS3231 RTC (J4, 1×6 vertical), HC-SR501 PIR (J5, 3P), speaker (J6, 2P), WS2812B strip (D1, 3P header), 5V input (J7, KF301-2P), GL5528 photoresistor + 10K divider
- Board outline **86.8 × 69.6 mm**, 2 layers, double-sided GND pour, **63 track segments / 0 vias**, official DRC **0 violations**; no mounting holes (corner pillars of the enclosure hold the board)
- Enclosure: 92 × 75 × 48 mm two-piece, PLA / 0.2 mm layer height / 20% infill, base bay holds 3× 18650 cells (~76 × 51 × 19 mm), top cover opens OLED / PIR / light-sensor windows, side slots for KF301 power, USB and strip wiring

> ⚠️ **Power**: 3-series 18650 (12.6V full) must **never** connect directly to J7! Step down to 5.0V via a buck converter such as XL4015, verify with a multimeter, then connect to J7.
> ⚠️ **Assembly**: ESP32 Super Mini USB port faces the board's bottom edge (silkscreen `USB`); insert the DFPlayer with pin1 aligned to J2.1 (silkscreen `DFPLAYER VCC 1`); other pin mappings in `hardware/README.md`. See hardware docs for the J3.2 errata (does not affect use).

## Pin assignment (firmware ↔ hardware)

| Function | GPIO | Super Mini physical pin | Note |
| --- | --- | --- | --- |
| I²C SDA | **8** | pin 4 | Shared by OLED + DS3231 |
| I²C SCL | **7** | pin 3 | Shared by OLED + DS3231 |
| WS2812B DIN | **6** | pin 2 | 12 LEDs (no current limiting in current firmware — mind the full-white current) |
| PIR OUT | **4** | pin 13 | Rising edge counts movement / night trigger |
| Light sensor (unused) | **5** | pin 1 | V1.0 firmware `LDR_PIN=5`, ADC2 shared with Wi-Fi, always reads 0; on-board GPIO1 / pin 10 reserved for a future upgrade |
| DFPlayer TX (UART1 TX) | **3** | pin 12 | → DFPlayer pin 2 RX (net `MP3_TX`) |
| DFPlayer RX (UART1 RX) | **10** | pin 6 | ← DFPlayer pin 3 TX (net `MP3_RX`) |
| 3V3 / 5V / GND | — | pin 14 / 16 / 15 | 3.3V from the Super Mini onboard LDO |

- Display driver: SSD1315 128×64 I²C (`U8G2_SSD1315_128X64_NONAME_F_HW_I2C` default constructor, `Wire.begin(8, 7)` in `setup()`)
- Audio: compatible DFPlayer Mini, **no-ACK mode** (`begin(serial, false, false)`), does not rely on `readFileCounts()`
- GPIO1 is unused by V1.0 firmware: the board routes the photoresistor divider to GPIO1 (ADC1_CH1) as a reserved upgrade, while firmware reads GPIO5 (ADC2) and conflicts with Wi-Fi, so lux stays 0 and night detection relies on PIR

## Project structure

```
├── platformio.ini          # PlatformIO config and dependencies
├── src/
│   └── main.cpp            # All firmware: web, OLED, LED effects, audio, RTC, PIR, sleep score
├── hardware/               # Schematic, PCB, assembly, parts, design notes
│   └── enclosure/          # 3D-printable enclosure STL
├── include/  lib/  test/   # PlatformIO reserved directories
├── LICENSE                 # MIT
├── README.md               # English (this file)
├── README.md               # English (this file)
├── README_CN.md            # Chinese version
└── DEBUG_LOG.md            # 31-entry troubleshooting log
```

## Build and flash

Using [PlatformIO](https://platformio.org/) (install the PlatformIO IDE extension in VS Code, then open this folder):

```bash
pio run -e esp32-c3-devkitm-1            # build
pio run -e esp32-c3-devkitm-1 -t upload  # flash (adjust port as needed)
pio device monitor                       # serial monitor, 115200
```

Libraries (declared in `platformio.ini` `lib_deps`):

- `adafruit/Adafruit GFX Library`
- `adafruit/Adafruit SSD1306`
- `adafruit/Adafruit NeoPixel`
- `dfrobot/DFRobotDFPlayerMini`
- `adafruit/RTClib`
- `olikraus/U8g2`

Current build usage: Flash ~65%, RAM ~13% (`esp32-c3-devkitm-1`).

## Usage

1. **Prepare the TF card**: format as FAT16/FAT32, put `0001.mp3` (sleep track) and `0002.mp3` (wake track) in the root, insert into the DFPlayer Mini.
2. **Power on**: soft green breathing self-test; two green breaths after the hotspot starts. ESP32 creates Wi-Fi hotspot **`RestLight`**, password **`12345678`**.
3. **Connect and open the console**: connect your phone or PC to the hotspot, browse to **`http://192.168.4.1`**.
4. **Operate**:
   - Tap "Sleep" → warm-orange breathing + `0001.mp3`; auto-switches to night-watch after 5 minutes
   - Tap "Wake" → warm-white chasing + `0002.mp3`
   - Tap "Night watch" → standby; PIR triggers soft-white light for 5 seconds and logs one waking event
   - Tap "Off" → standby
   - In the console you can sync RTC time, save schedules (default 22:00 sleep / 07:00 wake), and view the sleep score and tonight's waking chart

### HTTP endpoints

| Path | Description |
| --- | --- |
| `/` | Console web page |
| `/sleep` `/wake` `/night` `/off` | Switch mode (returns `OK`) |
| `/status` | Status JSON (mode/clients/cmd/time/date/greet/lux/schedule; 1.5 s polling) |
| `/history` | Last-12-hour waking log JSON (`scope=0` means RTC unsynced, no filtering) |
| `/clearlog` | Clear waking log |
| `/sleepstats` | Sleep score, grade, movement/waking/duration, 24-hour movement distribution |
| `/clearsleep` | Clear sleep-session data (also clears waking log) |
| `/settime?y=&mo=&d=&h=&mi=&s=` | Sync RTC time (invalid values such as `y<2024` return `BADTIME`) |
| `/setsched?sh=&sm=&wh=&wm=` | Set sleep/wake schedule (`OK` / `BADTIME`) |

## Tunable parameters (top of `src/main.cpp`)

| Macro / constant | Default | Purpose |
| --- | --- | --- |
| `ssid` / `password` | `"RestLight"` / `"12345678"` | SoftAP hotspot name and password |
| `LED_COUNT` | `12` | Number of WS2812B LEDs |
| `LDR_PIN` | `5` | V1.0 light-sensor ADC pin (ADC2, conflicts with Wi-Fi, not actually enabled) |
| Light threshold (in code) | `1500` | `lightVal < 1500` means dark |
| `autoSleepH/M`, `autoWakeH/M` | 22:00 / 07:00 | Default scheduled switching (editable in console) |
| `SLEEP_TO_NIGHT_MS` | 5 min | Sleep → night-watch auto-switch (adjust to track length) |
| `NIGHT_LIGHT_MS` | 5000 | Night-light duration |
| `NIGHT_COOLDOWN_MS` | 20000 | Cooldown after off, prevents standing still re-triggers |
| `NIGHT_REC_GAP_MS` | 30000 | Waking-log debounce |
| `LED_FRAME_MS` | 30 | LED refresh interval (non-blocking, `millis()`-driven) |

## Notes and known issues

- This project uses Wi-Fi SoftAP + WebServer, **not Bluetooth**.
- Compatible DFPlayer modules have no ACK response; the firmware runs in no-ACK mode — trust the screen `CMD:` / web display and actual sound for status.
- Board silk reads `RESTLIGHT V1.0`; J3.2 ground errata, J5 PIR order differing from common HC-SR501 modules, estimated enclosure window positions, and Gerber files not exported with the repo — see [`hardware/README.md`](hardware/README.md) and [`hardware/DESIGN_BRIEF.md`](hardware/DESIGN_BRIEF.md).

## Field troubleshooting quick reference (V1.0)

Issues hit on the assembled board — check these before digging into the 31-entry [DEBUG_LOG.md](DEBUG_LOG.md).

| Symptom | Check first | Fix |
| --- | --- | --- |
| **PIR insensitive / waking count never increases** | Pin order mismatch | Common HC-SR501 silk is `VCC / OUT / GND` (left +, middle out, right -), while on-board J5 is `3V3 / GND / OUT` — middle and right are swapped. Plug with crossed Dupont wires: module VCC → J5.1 (3V3, or 5V for better sensitivity), module OUT → J5.3 (GPIO4), module GND → J5.2 (GND) |
| **PIR still sluggish after rewiring** | Supply and potentiometer | HC-SR501 is rated 4.5–20V; 3.3V makes it dull — feed VCC from 5V with common ground. Turn the delay pot fully counter-clockwise (~5 s) and allow 30–60 s warm-up. Move laterally across the dome; software also enforces a 20 s cooldown and 30 s debounce |
| **OLED black / strip flashes once at power-on / hotspot `RestLight` missing** | 3V3 dragged down | Power off, **unplug the DS3231 RTC** and power on again (a reversed RTC drags 3V3 and I²C dead — the most frequent failure). Then verify OLED socket U2 `GND / 3V3 / SCL / SDA` against the module silk, and measure 3V3 ≈ 3.3 V |
| **XL4015 shows 4.8 V while flashing over USB** | USB 5 V back-feed | With the battery switch off, USB 5 V back-feeds the XL4015 output through the board's 5 V bus. The regulator is not running — harmless |
| **Board misbehaves after flashing** | Two 5 V sources fighting | Never run USB and the battery switch at the same time. Flash with USB only and switch off; before battery use, **unplug USB first, then turn on the switch**. Set XL4015 to a measured 5.0 V (never above 5.2 V) |
| **Web lux reading always 0, night trigger relies only on PIR** | By design in V1.0 | `LDR_PIN=5` is ADC2, exclusive with Wi-Fi, so AP-mode reads return 0; PIR drives the night trigger. Not a hardware fault |
| **ESP32 resets after long full-white strip animations** | 5 V current limit | V1.0 has no brightness cap; 12 WS2812B at full white draw ~720 mA over a 20 mil 5 V trace. Avoid sustained full white or power the strip separately with common ground |

## Version note

Both the firmware and hardware delivered here are **V1.0** (board silk `RESTLIGHT V1.0`). The photoresistor divider is wired to GPIO1 (ADC1_CH1) as a reserved upgrade path, but V1.0 firmware does not use it — it still reads `LDR_PIN=5`, so night detection is driven by PIR; the strip also runs uncapped. Enabling the light sensor or adding brightness limiting belongs to a future upgrade, not the V1.0 deliverable.

## License

[MIT License](LICENSE) © 2026 Gong-As
