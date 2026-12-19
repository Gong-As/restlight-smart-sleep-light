# restlight-smart-sleep-light

**RestLight · 智能睡眠管家 / 智能助眠灯** —— 一个基于 **ESP32-C3** 的床头睡眠灯项目（毕业设计）。

手机连接灯发出的 Wi-Fi 热点后，用浏览器即可切换助眠 / 唤醒 / 起夜守夜模式、设置定时、查看睡眠评分与起夜记录；
板载 OLED 显示时间、日期问候与当前模式，WS2812B 灯带随模式律动，DFPlayer Mini 播放助眠曲与唤醒曲，PIR 检测起夜和睡眠体动。

> 仓库名 `restlight-smart-sleep-light`；固件内热点名 / 网页标题仍为 `RestLight`。

## 功能特性

- **三种灯光模式 + 待机**
  - 助眠：暖橙 4 秒慢呼吸，DFPlayer 播放 `0001.mp3`《答案》；5 分钟后自动转入守夜监控
  - 唤醒：暖白流光追逐（亮点沿灯带跑），播放 `0002.mp3`《Love Story》
  - 起夜：守夜状态下 PIR 检测到人，柔白 1.8 秒呼吸点亮 5 秒后自动熄灭（20 秒冷却防连击）
  - 待机：灯带熄灭
- **定时自动切换**：DS3231 提供时钟，默认 22:00 自动进助眠、07:00 自动进唤醒，可在网页上修改；`dayKey` 防同一天重复触发
- **上电呼吸自检**：开机柔绿呼吸 1 次；Wi-Fi 热点启动成功绿呼吸 2 次、失败红呼吸 3 次（不再用闪烁）
- **OLED 显示**（1.3 寸 128×64，SSD1315，U8g2）：大号时间 + 秒、日期/星期、时段问候、模式大字与指示条、连接数点阵
- **内嵌 Web 控制台**（深色渐变卡片风，无外网依赖，不引任何 CDN）：
  - 时钟 + 日期 + 问候 + 一键校时
  - 定时设置（助眠/唤醒 时:分）
  - 睡眠质量分析：评分环、等级、三项统计（体动 / 起夜 / 时长）、按小时体动柱状图
  - 本夜起夜记录：最近 12 小时（跨零点自动衔接）的按小时柱状图
  - 模式按钮：助眠 / 唤醒 / 起夜监控 / 关闭
- **睡眠评分（0–100）**：`100 − 体动扣分（每 10 次扣 3，上限 40）− 起夜扣分（每次 5，上限 25）− 时长偏差扣分（理想 420–480 分钟，每偏差 30 分钟扣 5，上限 35）`；
  等级：≥85 优秀 / ≥70 良好 / ≥55 一般 / 其余较差（会话进行中不扣时长分）
- **数据掉电不丢**：起夜记录（环形缓冲最多 60 条，30 秒去抖防重复）与睡眠会话统计存于 NVS 内部闪存，减少擦写（60 秒脏写落盘）
- **光敏可选（当前固件按旧版接线，LDR=GPIO5）**：起夜判断为 `analogRead(LDR_PIN) < 1500`；GPIO5 属 ADC2、与 Wi-Fi 共用，AP 模式下读数可能失败/恒 0，等效于主要靠 PIR 触发。V1.1 PCB 的光敏已改到 GPIO1，见文末「固件版本说明」

## 硬件设计（PCB / 原理图 / 外壳）

完整资料在 [`hardware/`](hardware/) 目录：

| 文件 | 说明 |
| --- | --- |
| [`hardware/README.md`](hardware/README.md) | 硬件总览、引脚映射、模块座说明、电源注意、已知勘误 |
| [`hardware/schematic_P1.svg`](hardware/schematic_P1.svg) | 原理图（嘉立创 EDA Pro P1，11 个器件，V1.1） |
| [`hardware/pcb_layout.svg`](hardware/pcb_layout.svg) / [`hardware/pcb_top.png`](hardware/pcb_top.png) | PCB 布局图 / 顶层预览（V1.1） |
| [`hardware/assembly.png`](hardware/assembly.png) | 插装示意：9 个模块位、规格表与接线说明 |
| [`hardware/PARTS_AND_PINS.md`](hardware/PARTS_AND_PINS.md) | 器件库身份、逐脚网络、布局坐标、丝印清单 |
| [`hardware/DESIGN_BRIEF.md`](hardware/DESIGN_BRIEF.md) | 设计需求、整机网表、迭代记录（V1.0 → V1.1） |
| [`hardware/enclosure/`](hardware/enclosure/) | 3D 打印外壳 STL（上盖 + 底壳，含 3×18650 电池仓） |

- **模块插座底板**：ESP32-C3 Super Mini（2×8 排母座 J1）、DFPlayer Mini（两条 1×8 排母 J2/J3，列距 600mil）、
  1.3 寸 I²C OLED（U2，4P）、DS3231 RTC（J4，1×6 纵放）、HC-SR501 PIR（J5，3P）、喇叭（J6，2P）、
  WS2812B 灯带（D1，3P 排针）、5V 电源输入（J7，KF301-2P），光敏 GL5528 + 10K 贴片分压
- 板框 **86.8 × 69.6 mm**，2 层板，双面 GND 铺铜，**63 段走线 / 0 过孔**，官方 DRC **0 违规**；板面无安装孔（外壳四角限位柱卡住）
- 外壳：92 × 75 × 48 mm 两件套，PLA / 0.2 mm 层高 / 20% 填充，底部电池仓放 3 节 18650（约 76 × 51 × 19 mm），
  上盖开 OLED / PIR / 光敏三窗，侧壁开 KF301 电源、USB、灯带出线槽

> ⚠️ **电源**：3 串 18650（满电 12.6V）**严禁直连 J7**！必须经 XL4015 等降压模块降到 5.0V，万用表确认后再接 J7。
> ⚠️ **装配**：ESP32 Super Mini 的 USB 口朝板下边（丝印 `USB`）；DFPlayer 模块按 pin1 对 J2.1 插入（丝印 `DFPLAYER VCC 1`），
> 其余逐脚丝印见 `hardware/README.md`。J3.2 勘误请见硬件文档（不影响使用）。

## 引脚分配（固件 ↔ 硬件）

| 功能 | GPIO | Super Mini 物理脚 | 说明 |
| --- | --- | --- | --- |
| I²C SDA | **8** | pin 4 | OLED + DS3231 共用 |
| I²C SCL | **7** | pin 3 | OLED + DS3231 共用 |
| WS2812B DIN | **6** | pin 2 | 灯带 12 颗（当前固件不限流，注意亮白电流） |
| PIR OUT | **4** | pin 13 | 上升沿计体动 / 起夜触发 |
| 光敏 LUX | **5** | pin 1 | 旧版接线；ADC2 与 Wi-Fi 共用（V1.1 PCB 走 GPIO1 / pin 10） |
| DFPlayer TX（UART1 TX） | **3** | pin 12 | → DFPlayer 2 脚 RX（网络 `MP3_TX`） |
| DFPlayer RX（UART1 RX） | **10** | pin 6 | ← DFPlayer 3 脚 TX（网络 `MP3_RX`） |
| 3V3 / 5V / GND | — | pin 14 / 16 / 15 | 3.3V 由 Super Mini 板载 LDO 产生 |

- 显示驱动：SSD1315 128×64 I²C（`U8G2_SSD1315_128X64_NONAME_F_HW_I2C` 默认构造，`setup()` 中 `Wire.begin(8, 7)` 指定引脚）
- 音频：兼容版 DFPlayer Mini，**无 ACK 模式**（`begin(serial, false, false)`），不依赖 `readFileCounts()`
- 当前固件未使用 GPIO1：GPIO5 属 ADC2、与 Wi-Fi 冲突，V1.1 PCB 因此把光敏改到 GPIO1，详见文末说明

## 目录结构

```
├── platformio.ini          # PlatformIO 配置与依赖库
├── src/
│   └── main.cpp            # 全部固件：网页、OLED、灯效、音频、RTC、PIR、睡眠评分
├── hardware/               # 原理图、PCB、插装图、器件表、设计说明
│   └── enclosure/          # 3D 打印外壳 STL
├── include/  lib/  test/   # PlatformIO 预留目录
├── LICENSE                 # MIT
└── README.md
```

## 编译与烧录

使用 [PlatformIO](https://platformio.org/)（VS Code 安装 PlatformIO IDE 插件后打开本目录）：

```bash
pio run -e esp32-c3-devkitm-1            # 编译
pio run -e esp32-c3-devkitm-1 -t upload  # 烧录（按实际串口调整）
pio device monitor                       # 串口监视器 115200
```

依赖库（已写入 `platformio.ini` 的 `lib_deps`）：

- `adafruit/Adafruit GFX Library`
- `adafruit/Adafruit SSD1306`
- `adafruit/Adafruit NeoPixel`
- `dfrobot/DFRobotDFPlayerMini`
- `adafruit/RTClib`
- `olikraus/U8g2`

当前构建占用：Flash 约 65%，RAM 约 13%（`esp32-c3-devkitm-1`）。

## 使用方法

1. **准备 TF 卡**：格式化为 FAT16/FAT32，根目录放 `0001.mp3`（助眠曲）和 `0002.mp3`（唤醒曲），插入 DFPlayer Mini。
2. **上电**：灯带柔绿呼吸自检；热点启动成功后再绿呼吸 2 次。ESP32 创建 Wi-Fi 热点 **`RestLight`**，密码 **`12345678`**。
3. **连接并打开网页**：手机或电脑连接该热点，浏览器访问 **`http://192.168.4.1`**。
4. **操作**：
   - 点「助眠」→ 暖橙呼吸灯 + 播放 `0001.mp3`；5 分钟后自动转入守夜监控
   - 点「唤醒」→ 暖白流光 + 播放 `0002.mp3`
   - 点「起夜监控」→ 守夜待命，PIR 触发后柔白点亮 5 秒，并记录一次起夜
   - 点「关闭」→ 回到待机
   - 网页上可校对 RTC 时间、保存定时（默认 22:00 助眠 / 07:00 唤醒），并查看睡眠评分与本夜起夜柱状图

### HTTP 接口

| 路径 | 说明 |
| --- | --- |
| `/` | 控制台网页 |
| `/sleep` `/wake` `/night` `/off` | 切换模式（返回 `OK`） |
| `/status` | 状态 JSON（mode/clients/cmd/time/date/greet/lux/定时；1.5 s 轮询） |
| `/history` | 最近 12 小时起夜记录 JSON（`scope=0` 表示 RTC 未校时、不过滤） |
| `/clearlog` | 清空起夜记录 |
| `/sleepstats` | 睡眠评分、等级、体动/起夜/时长、24 小时体动分布 |
| `/clearsleep` | 清空睡眠会话数据（同时清起夜记录） |
| `/settime?y=&mo=&d=&h=&mi=&s=` | 校准 RTC 时间（`y<2024` 等非法值返回 `BADTIME`） |
| `/setsched?sh=&sm=&wh=&wm=` | 设置定时助眠/唤醒时间（`OK` / `BADTIME`） |

## 可调参数（`src/main.cpp` 顶部）

| 宏 / 常量 | 默认值 | 作用 |
| --- | --- | --- |
| `ssid` / `password` | `"RestLight"` / `"12345678"` | SoftAP 热点名与密码 |
| `LED_COUNT` | `12` | WS2812B 灯珠数量 |
| `LDR_PIN` | `5` | 光敏 ADC 引脚（旧版接线；V1.1 PCB 为 GPIO1） |
| 光敏阈值（代码内） | `1500` | `lightVal < 1500` 判为天黑 |
| `autoSleepH/M`、`autoWakeH/M` | 22:00 / 07:00 | 定时自动切换默认值（网页可改） |
| `SLEEP_TO_NIGHT_MS` | 5 分钟 | 助眠自动转守夜（按歌曲长度可调） |
| `NIGHT_LIGHT_MS` | 5000 | 起夜柔白点亮时长 |
| `NIGHT_COOLDOWN_MS` | 20000 | 熄灭后冷却，防站在原地反复触发 |
| `NIGHT_REC_GAP_MS` | 30000 | 起夜记录去抖 |
| `LED_FRAME_MS` | 30 | 灯效刷新间隔（非阻塞 millis 驱动） |

## 说明与已知问题

- 本项目是 Wi-Fi SoftAP + WebServer 方案，**不使用蓝牙**。
- DFPlayer 为兼容版时不存在 ACK 应答，固件按无 ACK 方式工作，状态以屏幕 `CMD:` / 网页显示与实际声音为准。
- 硬件 V1.1 的丝印版本文字、J3.2 接地勘误、外壳开窗估算位置、未随仓库导出 Gerber 等，详见 [`hardware/README.md`](hardware/README.md) 与 [`hardware/DESIGN_BRIEF.md`](hardware/DESIGN_BRIEF.md)。

## 固件版本说明（与 V1.1 PCB 的差异）

当前仓库的 `src/main.cpp` 是**在旧版接线（光敏 → GPIO5）上验证稳定**的版本，与 `hardware/` 中 V1.1 PCB 存在两处差异：

| 项目 | 当前 `src/main.cpp` | V1.1 PCB / 原理图 |
| --- | --- | --- |
| 光敏引脚 | `LDR_PIN 5`（GPIO5） | `LUX` 接 GPIO1（J1.10） |
| 灯带限流 | 不限流（满亮） | 5V 走线仅 20 mil，建议 `strip.setBrightness(128)` 限流 |

- **照 `hardware/` 打样 V1.1 PCB**：请把 `LDR_PIN` 改为 `1`（否则读的是未接的 GPIO5），灯带建议按需加 `strip.setBrightness(128)`。
- **旧版接线（光敏在 GPIO5）**：当前固件可直接使用。

## 许可证

[MIT License](LICENSE) © 2026 Gong-As
