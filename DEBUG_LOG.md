# RestLight — Debugging Log (31 Issues)

> Project: ESP32-C3-based smart sleep lamp (final-year project).
> Stack: PlatformIO + Arduino framework | Hardware: ESP32-C3 module-socket board + WS2812B + DFPlayer Mini + SSD1315 OLED + DS3231 + PIR + photoresistor.
> This is an engineering log, not a result report — a field manual for my future self.

[中文说明与实板排障速查](README_CN.md)

## 0. How to read this document

This project was not written on a blank sheet — it was built by hitting one bug after another and tearing things down repeatedly. So this log is organized by **timeline + issue ID**, not by feature module.

Every issue follows the same six-part structure:

| Section | Question it answers |
| --- | --- |
| Symptom | What I actually saw (be specific — you'll see it again) |
| Isolation | Which step narrowed it down, which hypotheses were disproven |
| Root cause | The real mechanism, in one sentence |
| Fix | What changed (code / wiring / design) |
| Verification | Why I'm confident the fix worked |
| Lesson | How to avoid it next time |

When you hit a problem, find the **symptom** in section 3 first. Don't read top to bottom.

## 1. System quick reference

### 1.1 Pin assignment (single source of truth)

| GPIO | Super Mini socket (J1) | Connected to | Note |
| --- | --- | --- | --- |
| GPIO6 | J1-2 | D1-2 (strip DIN) | LED data |
| GPIO7 | J1-3 | U2-3 (OLED SCL), J4-3 (RTC SCL) | I²C clock |
| GPIO8 | J1-4 | U2-4 (OLED SDA), J4-4 (RTC SDA) | I²C data; onboard blue LED blinks with data |
| GPIO10 | J1-6 | J2-3 (DFPlayer TX) | Module sends, MCU receives |
| GPIO5 | J1-1 | Nothing soldered (V1.0 firmware `LDR_PIN=5`) | ADC2, exclusive with WiFi — reads constant 0, photoresistor not enabled in V1.0 |
| GPIO1 | J1-10 | R1/R2 divider midpoint (reserved) | ADC1_CH1, no WiFi conflict; reserved for a future upgrade, unused by V1.0 firmware |
| GPIO3 | J1-12 | J2-2 (DFPlayer RX) | MCU sends, module receives |
| GPIO4 | J1-13 | J5-3 (PIR OUT) | Rising edge counts movement |
| 3V3 | J1-14 | U2-2, J4-5, J5-1, J2-1 | Module power |
| GND | J1-15 | All GND (incl. J7-2) | Common ground |
| 5V | J1-16 | D1-1 (strip VDD), J7-1 | Battery enters via XL4015 at J7 |

> **V1.0 firmware note**: the delivered V1.0 firmware is the verified-stable rollback — `LDR_PIN=5`, no `strip.setBrightness()` cap, default U8g2 HW I2C constructor with `Wire.begin(8,7)` in `setup()`. Because GPIO5 is the only ADC2 channel on ESP32-C3 and is mutually exclusive with WiFi, `analogRead(LDR_PIN)` always returns 0 in AP mode; night detection therefore runs on PIR alone. The board routes the divider to GPIO1 (J1-10, ADC1_CH1) as a reserved upgrade path, not used by V1.0.

### 1.2 Network and endpoints
- Hotspot: `RestLight` / password `12345678` / gateway `http://192.168.4.1`
- Control: `/` (page), `/sleep` `/wake` `/night` `/off`
- Data: `/status` (1.5 s polling), `/history` (10 s), `/sleepstats` (10 s)
- Reset: `/clearlog` (waking log), `/clearsleep` (sleep session)
- Config: `/settime` (time sync), `/setsched` (schedule)

### 1.3 Build
- Flash 65.4% (856 KB / 1280 KB), RAM 12.7% (41 KB / 320 KB).

## 2. Timeline: seven stages

| Stage | Theme | Entry state | Exit state |
| --- | --- | --- | --- |
| I | Does it compile / can I see it? | Won't build, screen black | Serial works, OLED lit |
| II | Can it connect? | Phone can't find hotspot | Phone opens the page |
| III | Does it obey? | Buttons don't respond, seconds of lag | Sub-second response |
| IV | Does it make sound? | Lights change, no audio | Each mode plays the right track |
| V | Can it compute? | Only on/off, no data | Waking log, sleep score, charts |
| VI | Can it be a physical product? | Breadboard mess | Schematic + PCB fab files |
| VII | Can the assembled board be trusted? | PIR dead, whole board dead after flash | Crossed Dupont wiring, verified stable V1.0 firmware |

## 3. Issue archive

### Stage I — make it run, make it light up

**P01 — Build fails: `SoftwareSerial.h` not found**
- Symptom: `fatal error: SoftwareSerial.h: No such file or directory`.
- Isolation: error points at the include line — not a syntax issue, the header simply doesn't exist.
- Root cause: `SoftwareSerial` is an AVR thing; the ESP32 family has no such library — it has hardware UART controllers, and the official path is `HardwareSerial`.
- Fix: removed `SoftwareSerial`, used `HardwareSerial mp3Serial(1)`, mapped UART1 to arbitrary GPIOs.
- Verification: build passes.
- Lesson: when porting code, first check whether the platform has the library before touching logic. Nearly every "soft serial" tutorial for ESP32 is copied from Arduino UNO.

**P02 — Serial full of garbage: all diagnostics useless**
- Symptom: serial monitor shows garbage, no baud rate fixes it.
- Isolation: DFPlayer had been wired to GPIO20/21 (UART0, U0RXD/U0TXD), which are hardwired on the dev board to the USB-to-serial chip. Writing to those pins fights the USB bridge.
- Root cause: GPIO20/21 (UART0) are not "free pins" — they're reserved for download/debug, only one master at a time.
- Fix: moved DFPlayer to UART1 + clean pins (GPIO3/GPIO10); moved diagnostics from serial to the OLED bottom line.
- Verification: serial clean, OLED shows status.
- Lesson: never use ESP32-C3 GPIO20/21 as normal GPIO — the USB-serial chip holds them, so they can't be driven high or low. Hit this a second time (see P11).

**P03 — OLED black: the driver chip is actually SSD1315**
- Symptom: `Adafruit_SSD1306` `begin()` succeeds, I²C acknowledges, but screen is black; filling white shows nothing.
- Isolation: I had treated `begin() == true` as proof of communication. Reading the library source revealed it blindly sends an init sequence then unconditionally `return true` (only false on memory allocation failure) — it never checks device acknowledgement. That "success" was a false signal.
- Root cause: the display driver is SSD1315 — register-compatible with SSD1306 but with a different init sequence, so the chip stays in "display off" — the classic "communicates but black" case.
- Fix: switched to U8g2 with the dedicated `U8G2_SSD1315_128X64_NONAME_*` driver, rewrote the display layer.
- Verification: screen lights up, layout preserved 1:1.
- Lesson: a library's return value is not hardware state. To check whether an I²C device exists, scan addresses yourself (`Wire.beginTransmission`, 0x01–0x7F).

**P04 — Repeated "blink twice": physical wiring used the wrong pin**
- Symptom: self-test kept reporting "single-line loose connection"; new wires, pin swaps, SDA/SCL swaps — all the same.
- Isolation: several rounds changed code on *assumed* pins — code said SDA=3/SCL=10 while wiring never changed. Only when I had the user re-check the pinout did we find GPIO7 was physically plugged into GPIO9.
- Root cause: the pins the code tested and the pins the screen used were not the same pair. Code and wiring were misaligned for so long that every "electrical diagnosis" was wrong.
- Fix: took physical wiring as truth (SDA=GPIO8 / SCL=GPIO7), aligned code, U8g2 constructor and comments in one pass.
- Verification: self-test reports "found 0x3C", screen normal.
- Lesson (the most expensive one): for wiring problems, align physical wiring with code definitions **before** diagnosing. Changing code on a false premise only moves you further from the truth. Also — without a multimeter, a "swap-pin experiment" beats guessing.

### Stage II — make it connect

**P05 — Phone can't find the RestLight hotspot**
- Symptom: OLED shows `AP:OK` (`softAP()` succeeded) but the network isn't in the phone's WiFi list.
- Isolation: `softAP()` succeeding only means the AP started, not that a phone can see it (TX power and channel both matter).
- Root cause: default TX power too low + channel landed in a crowded band.
- Fix: `WiFi.setTxPower(WIFI_POWER_19_5dBm)`, channel fixed to 6.
- Verification: phone finds and connects.
- Lesson: distinguish "service started" from "service reachable" — two different things, log them separately.

**P06 — Page loads, but buttons always say "connection failed"**
- Symptom: page loads fine, tapping a button pops "connection failed".
- Isolation: when a phone joins a hotspot with no internet, the OS decides "network unusable" and actively blocks `fetch` or even switches back to mobile data. The front-end `.then/.catch` turned that block into "connection failed".
- Root cause: not a code bug — the phone's network-probe mechanism.
- Fix: first tried a captive portal (DNS hijack + fake 200) to fool the probe; ultimately deleted all of it and went back to the simplest form: `fetch(url)` fire-and-forget, no response wait, no `.catch`.
- Verification: buttons stop erroring; status comes from `/status` polling.
- Lesson: in local peer-to-peer scenarios, "fire-and-forget + poll status" is far more robust than "wait for response". The more network-layer tricks (DNS hijack), the more you fight the phone OS.

### Stage III — make it obey (response speed)

**P07 — One tap takes 5 seconds to act**
- Symptom: every operation has ~5 s delay; web requests queue and time out.
- Isolation: `loop()` contained a `delay(5000)` (for the night light). WebServer is polled inside `loop()`, so a 5 s block means 5 s of queued requests.
- Root cause: blocking delay = main loop stalled.
- Fix: rewrote as a non-blocking state machine: `nightLightOn` + `nightLightStart` + `NIGHT_LIGHT_MS`, checking elapsed time with `millis()` each iteration.
- Verification: response back to the hundreds-of-milliseconds range.
- Lesson: in any ESP32 project running WebServer, not a single `delay()` is allowed in `loop()` or handlers. Use "record timestamp + check each iteration".

**P08 — Tapped, light changed, but mode didn't switch and nothing responds after**
- Symptom: tapped "sleep", yellow light came on, then the whole system stopped responding to any button, while the page still showed "command sent".
- Isolation: "command sent" is written immediately by JS — it doesn't mean the board received it. The real clue was "yellow on, then stuck" — execution stopped at `play()`. Reading the DFRobotDFPlayerMini source: `sendStack()` contains `while(_isSending){ waitAvailable(); }`, dead-waiting for an ACK.
- Root cause: compatible DFPlayer modules don't send ACK when the SD card has no matching file, so that `while` spins forever and welds the main loop.
- Fix: `myDFPlayer.begin(mp3Serial, false, true)` — second parameter disables ACK waiting, commands fire-and-forget.
- Verification: buttons respond instantly, modes switch normally.
- Lesson: any `while` wait inside a third-party library is a bomb — either disable it (turn off ACK) or wrap it with your own timeout.

**P09 — After disabling ACK, lights change but no sound**
- Symptom: P08 fixed, response fast, but "sleep" produces no sound.
- Isolation: while changing `begin()` I had also casually set `doReset` to false.
- Root cause: `doReset=false` means the module doesn't reset on power-up and doesn't rescan the TF card — its file table is empty, so nothing plays.
- Fix: `begin(mp3Serial, false, true)` — keep non-blocking, restore power-on reset/card detection.
- Verification: sound works.
- Lesson: when fixing a problem, change only the one parameter directly related to it. The second parameter you "also tweaked" is the next bug.

### Stage IV — make it play the right sound (the twistiest stage)

**P10 — Serial commands never play, but shorting GND to ADKEY1 does**
- Symptom: all serial commands fail. But touching a wire from DFPlayer ADKEY1 to GND plays immediately — proving module, SD card, speaker and power are all fine.
- Isolation: systematic elimination — swapping TX/RX no effect, series resistor no effect, changing files no effect. Then checked logic levels: compatible DFPlayer RX is 5V TTL with VIH ≈ 3.5 V, while ESP32 TX is only 3.3 V — the idle high sits below the threshold, so the start bit doesn't frame. ADKEY is active-low, so touching GND always triggers.
- Root cause: logic-level mismatch. Genuine DFRobot modules are 3.3V TTL; compatible ones are not.
- Fix: changed DFPlayer VCC from 5V to 3.3V (spec supports 3.2–5.0V). Module internal logic levels drop to 3.3V, matching ESP32. Cost: slightly lower volume.
- Verification: all serial commands work — `play(1)`/`play(2)`/`stop()` controllable.
- Lesson: check whether a module is a compatible clone — saving a few bucks can cost two days. For level mismatch, lowering the module's supply is simpler than adding a level shifter.

**P11 — Detour: ADKEY simulated button (abandoned, but instructive)**
- Idea: if serial won't work, use GPIO to pull ADKEY1 low to simulate a button.
- First failure: used GPIO20 to pull low — never played. A wire to GND played — proving "common ground fine, wire fine, module fine"; the only problem was GPIO20 can't output low (held by the onboard USB-serial chip, see P02).
- Second failure: switched to GPIO3/GPIO10, it played. But then found ADKEY1 shorted to GND is "play/pause" **toggle**, not "absolutely play track 1". Software used an `mp3Playing` flag to guess the toggle state — one wrong guess and everything desynced: sleep silent, wake plays the sleep track, "off" still sounds.
- Conclusion: toggle semantics fundamentally can't express "three definite states". Abandoned, returned to definite serial commands.
- Lesson: for definite states, use an interface that expresses absolute state (`play(n)`), never a relative toggle plus software state guessing. Code that guesses state will eventually be wrong.

**P12 — Physical buttons and MP3 serial fight over pins**
- Symptom: had designed 4 physical buttons (GPIO0/1/3/10); later MP3 serial took GPIO3/GPIO10.
- Root cause: ESP32-C3 has few clean pins: GPIO2/8/9 are strapping, GPIO18/19 are USB, GPIO20/21 are UART0 — leaving 0/1/3/4/5/6/7/10.
- Fix: disabled all physical buttons (`checkButtons()` commented out); control goes through the web only.
- Verification: build passes, web control normal.
- Lesson: draw a pin-allocation table **before** writing the first line of code. All 7 signal pins are crammed into 8 usable pins — any new peripheral collides.

### Stage V — make it compute (data and algorithms)

**P13 — [Biggest design flaw] Photoresistor reads constant 0**
- Symptom: light value on web and OLED always 0, system always thinks "dark". Initially thought the sensor was unplugged or the divider miswired.
- Isolation: checked ESP32-C3 ADC structure — ADC1 covers GPIO0–GPIO4, ADC2 has only GPIO5, and ADC2 is shared with WiFi. Official docs state ADC2 reads may fail once WiFi starts. This project runs an AP hotspot throughout, so `analogRead(GPIO5)` always returns 0.
- Root cause: ADC2 and WiFi are hardware-exclusive. Not broken hardware, not bad code — wrong channel.
- Fix: moved sensor from GPIO5 to GPIO1 (ADC1_CH1, J1-10). Why not GPIO0/GPIO2: GPIO2 is a strapping pin, and the divider pulls it low in darkness, which can drag the chip into download mode; GPIO1 has no such risk.
- Verification (at the time): readings changed with occlusion; `LUX_NIGHT_TH=1500` dark detection worked.
- **V1.0 delivery note**: for stability the delivered firmware rolled back to `LDR_PIN=5` and dropped `LUX_NIGHT_TH` / `LDR_DEMO_BYPASS`; the photoresistor is not enabled in V1.0, and night detection relies on PIR.
- Lesson: before choosing an ADC pin, check whether it's ADC1 or ADC2. On ESP32, "can read analog" and "can read analog while WiFi is on" are two different things. Put this on every ESP32 project checklist.

**P14 — Waking log: how to produce data without adding hardware**
- Requirement: need quantitative data for the defense, but no new sensor (MAX30102 needs skin contact — unrealistic at a bedside).
- Approach: reuse the PIR. Count only rising edges (LOW→HIGH), not level — because when a person keeps moving in bed, the level stays high and level-counting would count dozens.
- Implementation: `pollMotion()` samples every loop, 2-second debounce; waking = night-watch mode + dark + PIR rising edge + past cooldown; events stored in NVS (`Preferences`), 60-slot ring buffer, power-loss safe; index `(head - count + i + MAX) % MAX` retrieves in chronological order.
- Verification: records survive power cycle; one wave = +1, another wave within 30 s isn't double-counted.
- Lesson: model "events" and "states" separately. Record "something happened at a moment" (with timestamp), not "is someone there now".

**P15 — Bar chart ordering breaks across midnight**
- Symptom: last night's 2 AM and tonight's 2 AM merge into one bar; x-axis sorted 0→23 puts early-morning bars on the far left.
- Isolation: `drawChart` only accumulated by hour, ignoring date — effectively gluing all nights together. But the sleep score uses a per-session scope — the two cards had inconsistent statistical ranges.
- Root cause: missing the concept of a "time window".
- Fix: back-end `/history` returns only the last 12 hours (filtered by `now - 12*3600`, crossing midnight seamlessly); front-end collects hours in event order, so bars read 22→23→2→5.
- Verification: constructed 6 records including old ones from two days ago; 5 remain after filtering; DOM shows axes `['22h','23h','2h','5h']`, values `[1,1,2,1]`.
- Lesson: any "aggregate by hour" chart must carry a date or an explicit time window, or it will break across midnight.

**P16 — After reset, movement is never counted again**
- Symptom: after clearing sleep data, the person keeps moving but movement count stays 0.
- Isolation: `handleClearSleep()` set `sleepSessionActive = false` and stopped — no session restart.
- Root cause: clearing data ≠ stopping recording.
- Fix: branch on current mode — if in sleep/night mode, call `startSleepSession()` immediately after clearing; otherwise truly stop.
- Verification: movement keeps accumulating after reset.
- Lesson: define exactly what "reset" resets: data? session? or both? Write the semantics before the code.

**P17 — After reset, shows "100 excellent"**
- Symptom: right after clearing, the score ring shows 100 "excellent" — clearly misleading.
- Root cause: the score formula starts from 100; with all penalties at 0 it naturally yields 100 — with no data, the computed value is "perfect", not "excellent".
- Fix: front-end adds a "recording" condition: when `started && motion===0 && night===0 && dur<1`, show `--` + "recording" + "too little data, wait a bit for a score".
- Verification: three scenarios tested — not started → `--/not started`; just reset → `--/recording`, progress 0%; normal → 76/good, bar width 76%.
- Lesson: default values for empty data must not land on "best" or "worst" — land on "unknown". Basic courtesy of data visualization.

**P18 — Two reset buttons don't sync**
- Symptom: after clearing the waking log, the sleep card's night count still shows the old value.
- Root cause: `handleClearLog` doesn't clear `sessionNightEvents`, `handleClearSleep` doesn't clear `nightLog` — each clears its own.
- Fix: cross-clear both; front-end refreshes both cards after either succeeds.
- Verification: clearing either zeroes both cards.
- Lesson: when one dataset has multiple entry points, consolidate writes into one function — don't duplicate the write in two handlers.

**P19 — Sleep→night-watch only via a 5-minute timer**
- Symptom: ideally "auto-switch when the song ends", but only a fixed 5-minute timer works.
- Isolation: compatible DFPlayer doesn't return ACK (waiting disabled in P08), and the BUSY pin is floating on the schematic — software can't get a "playback finished" event.
- Root cause: missing hardware feedback signal.
- Fix: `SLEEP_TO_NIGHT_MS = 5 min` as a fallback — slightly longer than the song, by which time the person is asleep.
- Lesson: if hardware feedback is available, wire it. One BUSY wire turns "timer guessing" into "event-driven". Added to the TODO list.

### Stage VI — make it rhythmic, make it physical

**P20 — Strip stays one color, no "breathing"**
- Requirement: light should change rhythmically with state, not sit on a dead color.
- Implementation: `updateLedAnimation()`, `millis()` + `sin()` for phase, fully non-blocking, throttled to 30 ms/frame. Sleep: warm-orange 4 s slow breath; wake: warm-white chasing highlight (moves one LED every 85 ms); night: soft-white 1.8 s breath, off after 5 s; standby: off.
- Lesson: drive animation with "time math", not "loop waiting". One line of `sin(millis())` beats a pile of `delay()`.

**P21 — Power-on "red flash then green flash" too harsh**
- Requirement: a bedside device shouldn't flash on power-up.
- Fix: `bootBreath(r,g,b,cycles,period)` — sinusoidal breathing. Self-test green breath once, WiFi-ready green twice, failure red three times. Used only in `setup()` (network not up yet, delay acceptable); once in `loop()`, everything goes to non-blocking animation.
- Lesson: status indicators must consider the use case. A dev board flashing means "I can see it"; a bedside product flashing means "I woke the user".

**P22 — "Song suddenly silent", the second time**
- Symptom: fine yesterday, today "wake" has no sound, but OLED mode switches normally.
- Isolation: mode switching = `play(2)` command sent = code and serial are fine. Problem is on the speaker/module side.
- Root cause: loose Dupont wire (inevitable after long breadboard use).
- Fix: reinserted, power cycle, recovered. Zero code changes.
- Lesson: for "command sent but no effect", suspect physical connection first. A breadboard is a prototyping tool, not a product — a real reason to make a PCB.

**P23 — PCB layout: two components' bounding boxes overlap 66 mil**
- Symptom: after auto-routing, DRC reports a clearance error.
- Isolation: reading back geometry showed DFPlayer (U1) and OLED (U2) bounding boxes overlap 66 mil. OLED is a large 20.3×20.3 mm part — at the original coordinates it inevitably covers the DFPlayer.
- Fix: moved U2 up 150 mil → rip-up traces → reset board outline → re-route → re-pour copper → official DRC passed: true, 0 violations.
- Verification: 11 components, 12 nets, 63 track segments, 5 vias, DRC all pass.
- Lesson: place large parts first, fill gaps with small ones. Always eyeball bounding boxes before auto-routing.

**P24 — DFM reports 215 clearance violations (false positives)**
- Symptom: `pcb check` (DFM) reports 215 clearance violations — looks like a dead board.
- Isolation: one line in the tool output said "5 pad drill geometries unknown, Hole↔Track cannot be determined". With geometry missing, DFM conservatively flags every trace near a pad.
- Root cause: readback data lacks drill geometry, so detection degrades to the strictest assumption.
- Fix: trusted the official `pcb drc` (has real geometry) — 0 violations.
- Lesson: read the preconditions behind a tool's error count. 215 doesn't mean 215 errors — it can mean "5 unknowns × conservative assumption".

**P25 — Moving the photoresistor: a full code→schematic→PCB sync**
- After P13 located the ADC2 conflict, the sensor moved from GPIO5 (J3-10) to GPIO1 (J1-10). Three copies must change together, or the board is dead:
  - Firmware: `LDR_PIN 5 → 1`
  - Schematic: `sch no-connect --designator J1 --pin 10 --clear` (clear NC first or stub creation fails) → `sch disconnect --pin J3:10` → `sch connect --pin J1:10 --net LUX` → add NC to J3-10 → DRC 0 violations
  - PCB: `pcb rip-up --net LUX` → `import-changes` → `doc reload` → `pcb autoroute --net LUX` → `pour-rebuild` → DRC passed: true; connectivity J1:10→R1:2 PASS (1227 mil, 2 segments, 0 vias)
- Verification: pins consistent in all three places; firmware builds; PCB DRC 0 violations.
- Lesson: changing one hardware wire means three synchronized copies — firmware, schematic, PCB. Miss one and the returned board is scrap. Always do a "three-way pin check" afterward.
- **V1.0 delivery note**: the GPIO1 LUX route remains on the board as a reserved upgrade; V1.0 firmware did not adopt it.

**P26 — Chart "appears" to overflow on narrow screens**
- Symptom: screenshot shows the chart's right side cut off.
- Isolation: injected a probe reading `document.documentElement.scrollWidth` — `clientWidth = scrollWidth = 504`. No overflow at all. Edge headless ignored `--window-size`, viewport was fixed at 504 px — a screenshot-window artifact.
- Fix: although this was an artifact, the `#sleepChart` SVG did have a hard-coded 336 px, which would truly overflow on a 360 px screen (card inner width ~292 px). Added `max-width:100%; height:auto`.
- Lesson: diagnose layout with probe values, not screenshots. Also — "it didn't break this time" and "this will break eventually" are two different things; fix the latter too.

**P27 — Adding silkscreen: kill the "insert backwards and burn the board" risk**
- Background: two 15P sockets are left-right symmetric; a module can be inserted 180° reversed. Reversed, 5V pours into GPIO pads — irreversible damage, and "I'll remember the orientation" doesn't hold.
- Approach: added 14 free-text strings on top silk (layer 3) — J1 side labeled GND/3V3/TX/LUX/RX/5V/GND, J3 side SDA/SCL/LED/PIR, both ends marked `PIN1 END` / `PIN15 END`, center `RESTLIGHT V1.0`. Font 40–60 mil, stroke 6–8 mil (JLCPCB legibility floor ~32 mil; too-small text with thick strokes blurs into a blob).
- Verification: read back 14 strings' real bounding boxes and aligned each to pad centers (text center = pad y); `pcb drc` passed, 0 violations; `pcb check` silk-over-pad = 0, silk-off-board = 0, only pre-existing 90° WARNs on J1/J3 designators.
- Lesson: if silkscreen can eliminate an assembly risk, don't rely on memory. Text on a board costs almost nothing; getting it wrong is what costs money.

**P28 — Wrong socket footprint: 2×15 DevKitM-1 drawn at 2×8 Super Mini position**
- Symptom: board finished, DRC passed, silkscreen added — about to order, then the user sent the real pinout photo: only 8 holes per row. The board had 15 holes, 900 mil row spacing — nearly double the holes, 7.6 mm off in spacing. The module physically cannot be inserted — not "slightly off", but fundamentally unmountable.
- Isolation: ruled out routing, ruled out nets — the problem was footprint selection. Source of the design: "follow Espressif's official DevKitM-1 pinout", while the actual part in hand was ESP32-C3 Super Mini (22.52×18 mm, 2×8, 600 mil = 15.24 mm spacing). Their pin definitions aren't interchangeable — even flywires won't save it.
- Root cause: relied on official docs without checking the actual part in hand. Software runs on abstraction; hardware runs in millimeters. The same "ESP32-C3" has 3+ completely different physical forms (DevKitM-1 / Super Mini / custom module) — names differ by a few characters, footprint differs by 2×.
- Fix: (1) deleted the two 2×15 footprints in the schematic, replaced with a single 16P ESP32-C3 SuperMini socket (600 mil spacing), one component covering both rows; (2) remapped pins for Super Mini, reconnected 10 signal/power nets, marked 6 unused pins NC; (3) after PCB import-change the old footprint auto-removed, moved the socket to the board's left edge with USB facing the top edge, tore out all old traces, used the official autorouter (routability 1.000, 50 segments / 2 vias), re-poured copper; (4) deleted 13 old silkscreen strings, relabeled IO1/IO3/IO4/IO6/IO7/IO8/IO10, 3V3/GND/5V, added USB direction mark.
- Verification: schematic DRC passed; PCB DRC passed, 0 violations; silk-over-pad = 0; firmware unchanged — GPIO1/3/4/6/7/8/10 all exist on Super Mini, and GPIO1 is still ADC1_CH1, no WiFi conflict.
- Lesson: measure the actual part before drawing the board — don't assume the model from "official reference design". Caught just before ordering, rework cost was near zero; found after ordering it would be 5 scrap boards and a week. The bill for hardware errors grows with how late you find them.

**P29 — Six module sockets don't match the real parts: pin count, order, spacing all wrong**
- Background: after the Super Mini socket fix, before ordering, checked each module against the user's list — DS3231 has 6 pins, strip has 3 wires, speaker 2, PIR 3, plus 2 power wires for XL4015.
- Symptom: read out every socket's pad nets and checked one by one — 6 mismatches: (1) RTC position had only 4 holes, 6-pin module won't fit; (2) RTC order was 3V3/GND/SDA/SCL while the module is 32K/SQW/SCL/SDA/VCC/GND — even SDA and SCL were swapped; (3) OLED position put 3V3/GND first, common modules have GND first — reversed insertion burns the display; (4) DFPlayer two rows 18.03 mm apart center-to-center while the module is only 20 mm wide — headers hit the module body, can't seat fully; (5) strip position used 1.5 mm-pitch SMD LED pads — a 3-wire strip can't be soldered; (6) no 5V input on the board — XL4015's two wires have nowhere to go.
- Root cause: sockets are the "external contract" but were laid out for "routing convenience". Once pin order is fixed on the board, modules must follow the board's order — but module order is set by the manufacturer and won't accommodate your board. All four modules hit, so this wasn't a slip — a process step was missing: no "module pinout table" was written down before drawing.
- Fix: (1) RTC → 1×6 socket in order 32K/SQW/SCL/SDA/3V3/GND, first two NC; (2) OLED → GND/3V3/SCL/SDA; (3) DFPlayer → J2/J3 two 1×8 headers, 600 mil spacing (15.24 mm), left row pins 1-8, right row 9-16; (4) strip → 3P header labeled 5V/DIN/GND; (5) added J7 KF301-2P screw terminal for XL4015 5V and GND; (6) PIR socket was laid out as `3V3/GND/OUT`, which does **not** match the common HC-SR501 `VCC/OUT/GND` — left as-is on V1.0 and solved with crossed Dupont wires (P30).
- Verification: schematic DRC passed, 0 findings, 12 nets; PCB re-autorouted routability 1.000, 63 segments, 0 vias; PCB DRC passed, 0 violations; 19 silkscreen pin labels, silk-over-pad = 0; all 9 module sockets inside the board outline.
- Lesson: before drawing the board, transcribe every module's pin order into a table and check pin by pin, then place pads. Those 20 minutes save one board fab — and missing any one of these 6 issues means the returned board is "won't fit" or "burns on insert".

## 4. Twelve iron rules (distilled from the 31 issues)

1. Align before diagnose — when physical wiring and code disagree, every diagnosis is garbage (P04).
2. Return value ≠ hardware state — a library saying "success" doesn't mean the device is online; scan the address (P03).
3. Change one variable at a time — the second parameter you "also tweaked" is the next bug (P09).
4. No `delay()` in `loop()` — a blocked main loop means every web request times out (P07).
5. Treat every `while` wait in a library as a bomb — disable it or add a timeout (P08).
6. Check three things before picking a pin — is it strapping, is it ADC2, is it taken by USB/UART (P11/P12/P13).
7. Wire hardware feedback whenever available — one BUSY line buys event-driven instead of timer-guessing (P19).
8. Empty data must not display as "best" — default to "unknown" (P17).
9. One dataset, one write entry point — multiple writers will eventually disagree (P18).
10. One wire change means three copies — firmware, schematic, PCB (P25).
11. Net names are not a pinout — verify the module's physical left/middle/right silk (P30).
12. Whole-board failure after a flash is not proof of a code regression — reproduce before blaming the diff (P31).

## 5. Current status and TODO

### 5.1 Done and verified
- Firmware builds: Flash 65.4%, RAM 12.7%.
- Four modes (standby/sleep/wake/night) + LED rhythm + power-on breathing.
- Sleep→night auto-switch at 5 min; night 30 s debounce + 20 s cooldown.
- Waking log in NVS with 60-entry ring buffer.
- Sleep score (movement/waking/duration) + native SVG charts.
- Schematic DRC 0 violations; PCB DRC passed — 11 components / 12 nets / 63 traces.
- V1.0 delivered firmware verified stable on the assembled board (hotspot, web, OLED, DFPlayer, PIR, strip); photoresistor reserved, not enabled.

### 5.2 TODO (by priority)
| # | Item | Why |
| --- | --- | --- |
| 1 | Export Gerber for a future re-fab | Prototype already ordered and assembled; Gerber not committed to the repo |
| 2 | Add silkscreen orientation marks (done, see P27) | 2×8 socket is fully symmetric; reversed insertion pours 5V into IO |
| 3 | Enable the photoresistor (future upgrade, not V1.0) | V1.0 reads `LDR_PIN=5` (ADC2); enable GPIO1 + consider `strip.setBrightness(128)` (P13/P25) |
| 4 | Wire the BUSY pin to a free GPIO | Replace the 5-min timer with a "playback finished" event (P19) |
| 5 | Battery-level detection (divider into ADC1) | Defense runs on battery — need to see when it's low |

### 5.3 Known risks (written down, not hidden)
- WS2812B logic level marginal: at 5V supply VIH≈3.5V but GPIO is 3.3V. Works in testing but not within spec — production should add a level shifter or series resistor.
- GPIO8 multiplexing conflict: GPIO8 is both the onboard RGB LED DIN and a strapping pin. As I²C SDA, the onboard LED may flicker with traffic (cosmetic, no functional impact).
- DFPlayer compatible module: level mismatch bypassed by lowering supply to 3.3V, volume is low — genuine part fixes it (P10).
- PIR accuracy: only senses large motions, misses turns in bed — trade debounce window for precision (P14).

## 6. Appendix: key decision records

| Decision point | Chosen | Rejected | Reason |
| --- | --- | --- | --- |
| Serial library | `HardwareSerial` (UART1) | `SoftwareSerial` | ESP32 has no such library (P01) |
| Display library | U8g2 + SSD1315 driver | `Adafruit_SSD1306` | Driver chip mismatch (P03) |
| Audio control | Serial `play(n)` definite commands | ADKEY toggle | Toggle + state guessing always fails (P11) |
| Audio supply | 3.3V | 5V + level shifter | Compatible-module level mismatch, lowering supply simplest (P10) |
| Sensor channel (V1.0) | GPIO5 `LDR_PIN=5`, unused/unreliable; GPIO1 reserved on board | Adopt GPIO1 in V1.0 firmware | ADC2 exclusive with WiFi; V1.0 relies on PIR, GPIO1 kept for upgrade (P13/P25) |
| Chart implementation | Hand-drawn native SVG | Chart.js CDN | Device has no internet, can't depend on CDN |
| Sleep data source | PIR movement | MAX30102 HR/SpO2 | Needs skin contact, unrealistic at bedside |
| Sleep→night switch | 5-min timer | Read playback-end event | Compatible module no ACK, BUSY floating (P19) |
| Control channel | Web page | Physical buttons | Clean pins taken by MP3 serial (P12) |
| Board form | Module-socket board | Full SMD integrated | Hand-solderable, swappable modules, presentable at defense |

## Stage VII — assembled board reality

**P30 — PIR socket order drawn backwards vs. common HC-SR501**
- Symptom: PIR felt dead — waving in front of the sensor produced no night light and no increment in the waking count.
- Isolation: read back J5 pad nets (`3V3 / GND / OUT`) and compared with the physical module silk (`VCC / OUT / GND`): middle and right were swapped. Straight insertion tied module OUT to GND.
- Root cause: the board socket was drawn from net names without checking the module's left/middle/right silk order (same process gap as P29).
- Fix: no PCB re-spin, no code change — crossed Dupont wires: module VCC → J5.1 (3V3, or 5V for better sensitivity), module OUT → J5.3 (GPIO4), module GND → J5.2 (GND). Also turned the delay pot fully counter-clockwise, allowed 30–60 s warm-up, and fed VCC from 5 V (HC-SR501 is rated 4.5–20 V, dull on 3.3 V).
- Verification: night trigger and waking log count work normally.
- Lesson: net names alone are not a pinout — transcribe the physical module's left-to-right silk and check it against the board pads before fab. A three-wire sensor reversed in the middle is a silent failure, not a sensitivity problem.

**P31 — Whole board dead after flashing "latest" firmware, recovered on V1.0 rollback**
- Symptom: right after flashing the newer firmware, OLED black, strip flashed once at power-on, and the `RestLight` hotspot / web console could not be reached.
- Isolation: power sequence verified (USB unplugged before battery switch on), XL4015 output measured 5.0 V, PlatformIO reported no upload error. Code diff was only three items (`LDR_PIN 1→5`, removing `strip.setBrightness(128)`, U8g2 default constructor); inspecting U8g2 + ESP32 `Wire.cpp` showed the repeated `Wire.begin(8,7)` returns early when the bus is already initialized, so none of the three can stall the AP or the whole board.
- Root cause: not reproducible from code — most likely a transient power/I²C fault (a reversed RTC had previously dragged 3V3 and I²C dead), cleared by the power cycle and module reseating that happened during reflashing.
- Fix: power off → reseat RTC and OLED modules → power on; keep the battery switch off while flashing over USB, never run both 5 V sources together.
- Verification: V1.0 firmware verified stable on the assembled board.
- Lesson: do not pin a whole-board failure on the last diff just because it happened right after; reproduce it first, and keep a known-good firmware with a power-off/reseat checklist (see `README_CN.md` field troubleshooting).

---

*Document role: engineering log. For every future change, add a new P-number entry here first, then touch the code.*
