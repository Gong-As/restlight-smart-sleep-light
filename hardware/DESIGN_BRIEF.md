# restlight-smart-sleep-light 硬件设计蓝图

> 项目：基于 ESP32-C3 的智能助眠灯（毕业设计）
> 用途：在嘉立创 EDA Pro 中绘制原理图 + PCB，并开源到 GitHub
> 最后更新：2026-12-24（对应 V1.0 交付版）

## 1. 项目概述

RestLight 是放在床头的智能睡眠灯：ESP32-C3 开 SoftAP 热点 `RestLight`（`http://192.168.4.1`）提供网页控制，
驱动 WS2812B 灯带做助眠 / 唤醒 / 起夜灯光，DFPlayer Mini 放助眠曲与唤醒曲，DS3231 提供时间与定时自动切换，
PIR 检测起夜和睡眠体动并给出睡眠评分。全部电路做成一块 **模块插座底板**：现成模块直接插排母，不焊裸芯片。

## 2. 需求与方案

| 需求 | 方案 |
| --- | --- |
| 主控要 Wi-Fi + 足够 GPIO + ADC | ESP32-C3 Super Mini（2×8 16 脚，USB-C + 板载天线） |
| 深夜助眠 / 清晨唤醒灯光 | 3 线 WS2812B 灯带，12 颗，5V 供电，DIN 接 GPIO6 |
| 助眠曲 / 唤醒曲 | DFPlayer Mini（TF 卡 `0001.mp3` / `0002.mp3`），UART1 9600 8N1 |
| 时间 / 定时 | DS3231 RTC 模块（I²C，带备用电池） |
| 起夜与体动检测 | HC-SR501 PIR 模块（数字 OUT → GPIO4 上升沿） |
| 环境光照（预留） | 板上 GL5528 光敏 + 10K 分压 → GPIO1；V1.0 固件未启用，起夜触发实际由 PIR 承担 |
| 显示 | 1.3 寸 128×64 I²C OLED（SSD1315，U8g2 驱动），显示大时间、日期、问候、模式 |
| 供电 | 外部 5V（床头适配器或 3 串 18650 + XL4015 降压到 5V）从 KF301 端子输入 |
| 制作门槛 | 模块插座板：只焊排母/排针/端子 + 一颗光敏 + 一颗贴片电阻 |
| 成本与尺寸 | 2 层板，86.8 × 69.6 mm，双面 GND 铺铜，无安装孔（配 3D 打印外壳） |

## 3. 主控引脚矩阵（除光敏预留外，与 V1.0 `src/main.cpp` 宏逐一核对）

环境 `esp32-c3-devkitm-1`（PlatformIO），芯片 ESP32-C3。物理脚号按 Super Mini 2×8 排列：
pin 1–8 一列、pin 9–16 一列，pin 1 与 pin 16 同端（USB 端）。

| 功能 | 固件宏 | GPIO | 物理脚 | 网络 | 外设 |
| --- | --- | --- | --- | --- | --- |
| I²C 数据 | `I2C_SDA` | 8 | 4 | `SDA` | OLED SDA + RTC SDA |
| I²C 时钟 | `I2C_SCL` | 7 | 3 | `SCL` | OLED SCL + RTC SCL |
| 灯带数据 | `LED_PIN` | 6 | 2 | `LED_DIN` | D1.2 |
| 光敏（预留未启用） | 板上 GPIO1；V1.0 固件 `LDR_PIN=5` | GPIO1 / 5 | 10 / 1 | `LUX` / — | R1/R2 分压中点（ADC1_CH1）；V1.0 固件读 GPIO5（ADC2，与 Wi-Fi 冲突，恒 0） |
| DFPlayer RX（ESP TX） | `MP3_UART_TX` | 3 | 12 | `MP3_TX` | J2.2（DFPlayer 2 脚 RX） |
| DFPlayer TX（ESP RX） | `MP3_UART_RX` | 10 | 6 | `MP3_RX` | J2.3（DFPlayer 3 脚 TX） |
| PIR 输出 | `PIR_PIN` | 4 | 13 | `PIR_OUT` | J5.3 |
| 3V3 | — | — | 14 | `+3V3` | 各模块 3.3V |
| 5V | — | — | 16 | `+5V` | J7 输入 / 灯带 5V |
| GND | — | — | 15 | `GND` | 共地 |

pin1(GPIO5) 未接器件，但 V1.0 固件 `LDR_PIN=5` 在读它（ADC2 与 Wi-Fi 冲突）；其余悬空：pin5(GPIO9)、pin7(GPIO20)、pin8(GPIO21)、pin9(GPIO0)、pin11(GPIO2)。

### 引脚选择理由与冲突检查

- **GPIO5 不能做光敏（板上预留 GPIO1 的原因）**：ESP32-C3 的 ADC2 仅 GPIO5 一路，且与 Wi-Fi 共用；本项目全程 SoftAP，
  ADC2 读取会失败（恒 0）。板上故把分压预留到 **GPIO1（ADC1_CH1）**，与 Wi-Fi 无关；但 V1.0 交付固件未启用该预留，仍读 GPIO5。
- **不选 GPIO2 做光敏**：GPIO2/8/9 是 C3 的 strapping 脚；分压在暗时把节点拉低，放 GPIO2 会被拉进下载模式。
- **GPIO8 做 I²C SDA**：虽是 strapping 脚，但 I²C 有上拉、复位采样时为高，不影响启动。
- **DFPlayer 走 UART1（GPIO3 TX / GPIO10 RX）**：GPIO20/21 是 UART0，被板载 USB 串口芯片占用，接 DFPlayer 会乱码并干扰下载。
- **灯带 DIN 用 GPIO6**：非 strapping、非 ADC、远离 UART0。
- **PIR 用 GPIO4**：普通输入，内部下拉/外部模块推挽输出均可。
- OLED 与 RTC 共用一组 I²C（GPIO7/8）：OLED 地址 `0x3C`，DS3231 地址 `0x68`，不冲突。

## 4. 整机网表

### 4.1 电源树

```
外部 5V（适配器 或 3 串 18650 → XL4015 降至 5.0V）
   │  J7 KF301-2P（+5V / GND）
   ├─> +5V ──> J1.16（Super Mini 5V 脚，板载 LDO → 3V3）
   └─> +5V ──> D1.1（WS2812B 灯带 5V；12 颗，固件亮度 128 限流）
3V3（由 Super Mini pin14 输出）
   └─> +3V3 ──> J2.1(DFPlayer VCC) / U2.2(OLED) / J4.5(RTC) / J5.1(PIR) / R1.1(光敏分压)
GND ──> J7.2 / J1.15 / J2.7 / J3.2 / U2.1 / J4.6 / J5.2 / R2.2 / D1.3 + 双面铺铜
```

- 板上**无稳压、无降压、无充电管理**；5V 是唯一输入，3V3 来自 Super Mini 板载 LDO 的 3V3 脚。
- 3 串 18650 满电 12.6V **绝不能直连 J7**；必须 XL4015 输出调到 5.0V 并用万用表确认。

### 4.2 信号网（12 网络）

| 网络 | 连接 |
| --- | --- |
| `+5V` | J7.1, J1.16, D1.1 |
| `+3V3` | J1.14, J2.1, U2.2, J4.5, J5.1, R1.1 |
| `GND` | J7.2, J1.15, J2.7, J3.2, U2.1, J4.6, J5.2, R2.2, D1.3 |
| `SDA` | J1.4, U2.4, J4.4 |
| `SCL` | J1.3, U2.3, J4.3 |
| `LED_DIN` | J1.2, D1.2 |
| `MP3_TX` | J1.12, J2.2 |
| `MP3_RX` | J1.6, J2.3 |
| `SPK1` | J2.8, J6.1 |
| `SPK2` | J2.6, J6.2 |
| `PIR_OUT` | J1.13, J5.3 |
| `LUX` | J1.10, R1.2, R2.1 |

## 5. 原理图分块（P1，11 器件）

| 区块 | 器件 | 说明 |
| --- | --- | --- |
| 主控 | J1 | ESP32-C3 SuperMini_TH，16 脚单器件符号；NC 脚打叉 |
| 音频 | J2 + J3 + J6 | DFPlayer 座拆成两条 1×8 母座（库内无 600mil 双排 2×8 座）；J3 仅一脚接地，其余 NC |
| 显示 | U2 | 1.3" OLED 4P 插座（GND / 3V3 / SCL / SDA） |
| 时钟 | J4 | DS3231 1×6 插座，32K/SQW 两脚 NC |
| 感应 | J5 + R1 + R2 | PIR 3P；光敏分压（R1 直插 + R2 0805） |
| 灯光 | D1 | WS2812B 3P 排针（5V / DIN / GND） |
| 电源 | J7 | KF301-2P 接线端子（+5V / GND） |

## 6. BOM

| 位号 | 物料 | 数量 | 备注 |
| --- | --- | --- | --- |
| J1 | 2.54mm 1×8 母座 ×2（或 2×8 母座，600mil 列距 / 15.24mm） | 1 套 | 插 ESP32-C3 Super Mini；也可用排针把 Super Mini 焊死 |
| J2, J3 | 2.54mm 1×8 母座（316-87-108-41-002101），两条列距 600mil | 2 | 插 DFPlayer Mini |
| U2 | 2.54mm 1×4 母座 | 1 | 插 1.3 寸 128×64 I²C OLED（SSD1315） |
| J4 | 2.54mm 1×6 母座 | 1 | 插 DS3231 RTC 模块 |
| J5 | 2.54mm 1×3 排针 | 1 | 插 HC-SR501 PIR（板上 3V3/GND/OUT，与常见模块 VCC/OUT/GND 相反，需杜邦线交叉） |
| J6 | 2.54mm 1×2 排针 | 1 | 接喇叭（≤3W） |
| D1 | 2.54mm 1×3 排针 | 1 | 接 3 线 WS2812B 灯带（5V/DIN/GND） |
| J7 | KF301-2P 5.0mm 螺钉端子 | 1 | 5V 电源输入 |
| R1 | GL5528 光敏电阻（5mm，直插） | 1 | 可选；V1.0 固件未启用光敏，仅作后续升级预留 |
| R2 | 10K 贴片电阻（0805 焊盘，0603/0805 均可焊） | 1 | 分压下臂 |
| — | 已含：ESP32-C3 Super Mini、1.3" OLED、DFPlayer Mini + TF 卡 + 喇叭、DS3231、HC-SR501、WS2812B 灯带 12 颗、5V 电源/XL4015、3 节 18650 电池盒 | — | 均为现成模块 |

## 7. PCB 约束

- 2 层，板框约 86.8 × 69.6 mm（V1.0 定稿）；双面 GND 铺铜；信号 10mil、电源 20mil。
- 布局按信号就近：I²C 在 J1 右侧 → OLED/RTC；UART 到 DFPlayer 在上方；灯带在右上；PIR/喇叭在右侧；电源在左下。
- OLED 模块（约 35.5 × 33 mm）占位区域内不放器件，屏体抬高/居中；DFPlayer 上方留 TF 卡插拔空间。
- 排母列距 600mil（15.24mm）由模块引脚行距决定；DFPlayer 在库里没有 600mil 双排座，所以拆成两片 1×8 母座手动摆位。
- 板边无安装孔：外壳四角限位柱卡住 PCB。

## 8. 迭代记录

### 早期草稿（2026-12-12）— 按 ESP32-C3-DevKitM-1（2×15）绘制（已作废）

- 需求确认：模块插座板、先原理图后 PCB、自动板框。
- 流程：`sch place` 逐件放 → `sch autoconnect` 打网名 → `sch no-connect` 打叉 → `sch drc` → `pcb import-changes` → 布局 → `pcb outline-fit` →
  `pcb autoroute --layers 1,2 --ignore-net GND` → 双面 `pcb pour-fit GND` → `pcb drc`。
- 结果：10 器件、12 网络、68 段走线、5 过孔、DRC passed；板框约 86.6 × 69 mm。
- 已知遗留：按乐鑫 DevKitM-1 的 2×15 脚、900mil 列距画主控座，**实物不符**（见下文 Super Mini 定稿起因）。

### 2026-12-13 — 板上光敏分压改到 GPIO1（预留，未进入 V1.0 固件）

- 原理图断开旧脚、补 NC、`LUX` 接到 J1.10；PCB `rip-up --net LUX` → `import-changes` → `autoroute --net LUX` → 重铺 → DRC passed。
- 当时代码曾同步 `LDR_PIN 5 → 1` 并加 `LUX_NIGHT_TH 1500`、`LDR_DEMO_BYPASS 1`；但实板调试后 V1.0 交付固件回退到 `LDR_PIN=5`、取消演示宏，光敏接口仅作后续升级预留（详见根目录 README「版本说明」）。

### 2026-12-13 — V1.0 定稿：主控座改 Super Mini（2×8）并整体重画

起因：用户核对实物照片，手上是 **ESP32-C3 Super Mini（2×8，600mil 列距，22.5 × 18mm）**，早期草稿的 2×15 座子插不进。
板子尚未下单，返工零成本；固件一行未改（所用 GPIO 在 Super Mini 上齐全）。

同时按实物核对结果修正 6 处模块座：

1. **U2 OLED**：1.3 寸 12864 I²C，板上顺序定为 `1=GND 2=3V3 3=SCL 4=SDA`（原库符号 VCC/GND 在前，与常见实物相反，易反插烧屏）。
2. **J2 + J3 DFPlayer**：两排 1×8 母座，列距 **600mil**；J2 = 1–8 脚，J3 = 16–9 脚。
3. **J4 DS3231**：4P 改 **1×6**（32K/SQW/SCL/SDA/VCC/GND），纵放在右边缘（x=3670, y≈1900–2400），前两脚 NC。
4. **D1 灯带**：原贴片灯珠焊盘（1.5mm 间距）改 **1×3 排针**（5V/DIN/GND），180° 使丝印自左向右为 5V/DIN/GND。
5. **J7 电源输入**：新增 **KF301-2P** 5V 输入（原设计无 5V 输入口，J1 的 5V 排针只能走杜邦线）。
6. **J1 主控**：换成 `ESP32-C3 SuperMini_TH`（16 脚单符号），模块体 x 741…1459 / y 858…1813mil，USB 端朝板下边并加 `USB` 丝印。

丝印：J1 两侧逐脚 `IO6/IO7/IO8/IO10`、`IO1/IO3/IO4/3V3/GND/5V` + `USB`；J2 侧 `DFPLAYER`、`VCC`、`1`；
J4 逐脚 `32K/SQW/SCL/SDA/3V3/GND`；D1 `5V/DIN/GND`；J7 `5V IN/GND`；板名 `RESTLIGHT V1.0`。

施工结果：删旧 2×15 座 → `pcb import-changes` → 定位各座 → `rip-up` → 自动布线 **63 段 / 0 过孔** → 双面 GND 铺铜 →
官方 `pcb drc` **passed，0 违规**；布局无器件重叠；`J1:10 → R1:2` 连通验证 PASS。

### 2026-12-15 — 3D 打印外壳

- 两件套 FDM 外壳 STL（`enclosure/RestLight_Top.stl`、`RestLight_Bottom.stl`）：外尺寸 92 × 75 × 48 mm，壁厚 2 mm；
  底壳含 3 节 18650 电池仓（腔体 76.5 × 51.5 × 20 mm，左壁出线槽、隔板走线缺口 14 × 26 mm）与 PCB 内腔 88 × 71 mm + 四角限位柱；
  上盖开 OLED / PIR / 光敏三窗，左右壁开 KF301 电源、USB、灯带出线槽。PLA 0.2mm 层高 20% 填充。
- 开窗位置按元件坐标估算，打印前建议实测比对。

### 2026-12-18 — 灯带供电复核（V1.0 未限流）

- 确认 D1.1 的 `+5V` 已与 J7.1、J1.16 共网 → 灯带无需单独供电，5V 从 J7 进即可。
- 风险：12 颗 WS2812B 全白峰值约 720mA，板上 +5V 走线 20mil 且与 ESP32 共用，电流突变可能拉低 5V 导致复位。
  当时曾加 `strip.setBrightness(128)` 限流，但 V1.0 交付固件回退为不限流；使用时避免长时间全白，或给灯带单独 5V 供电并共地。

## 9. 验证结果（V1.0 最终回读）

- 原理图 P1：11 器件、12 网络；`sch drc` passed。
- PCB：`pcb drc` passed，0 违规；63 段走线，0 过孔；双面 GND 铺铜。
- 板框 3419 × 2741 mil（86.84 × 69.62 mm），器件外框 0 重叠。
- V1.0 交付固件对表：`I2C_SDA 8 / I2C_SCL 7 / LED_PIN 6 / MP3_UART_RX 10 / MP3_UART_TX 3 / PIR_PIN 4 / LDR_PIN 5`；板上 `LUX` 接 GPIO1 为后续升级预留、V1.0 未启用，灯带亦未限流（详见根目录 README「版本说明」）。
- 交付图：`schematic_P1.svg`、`pcb_layout.svg`、`pcb_top.png`、`assembly.png`。

## 10. 遗留与已知问题

1. **J3.2 接地勘误**：模块插入后 J3 自左向右为 16→9 脚，J3.2 实为模块 15 脚（USB-），模块 10 脚 GND 在 J3.7。
   实板可用（7 脚 GND 已由 J2.7 接地，USB- 接地无影响）；下一版将 GND 移到 J3.7，飞线可选。
2. **PIR 座引脚顺序**：J5 为 `3V3 / GND / OUT`，与常见 HC-SR501 的 `VCC / OUT / GND` 中间和右边相反，实板需用杜邦线交叉（见根目录 README「实板排障速查」）。
3. **若干座无逐脚丝印**：J5（PIR）、J6（喇叭）、U2（OLED）需按 `README.md` / `assembly.png` / 模块自身丝印核对。
4. **外壳开窗**为估算位置，与实物可能有偏差。
5. 固件内热点名 / 网页标题 / 嘉立创 EDA 工程名仍为 `RestLight`，未随 GitHub 仓库名 `restlight-smart-sleep-light` 改名。
6. Gerber 未随仓库导出：请在嘉立创 EDA Pro 工程 `RestLight` 内手动导出。
7. **光敏未启用**：V1.0 固件 `LDR_PIN=5`（ADC2 与 Wi-Fi 冲突），网页光照值恒 0、起夜只靠 PIR；启用光敏与灯带限流属于后续升级，不在 V1.0 交付范围。

## 11. 开源许可

MIT License，与项目主体一致。
