# restlight-smart-sleep-light 硬件设计（V1.0）

> **固件版本说明**：仓库 `src/main.cpp` 与本硬件同为 **V1.0 交付版**（已实板验证稳定）。光敏分压接到 GPIO1（J1.10）作为后续升级预留，V1.0 固件未启用，仍读取 `LDR_PIN=5`（ADC2 与 Wi-Fi 互斥，读数恒 0），起夜触发实际由 PIR 承担；灯带也不做亮度限制。详见根目录 README「版本说明」与「实板排障速查」。

基于 [src/main.cpp](../src/main.cpp) 引脚定义设计的 **模块插座底板**（不焊裸芯片，全部现成模块用 2.54mm 排母/排针插接），
使用嘉立创 EDA Pro 绘制。当前 V1.0 是适配 **ESP32-C3 Super Mini** 的定稿（早期按 DevKitM-1 2×15 画的草稿已作废）。

## 设计概览

| 项目 | 参数 |
| --- | --- |
| 主控 | **ESP32-C3 Super Mini**（2×8 排母座 J1，600mil 列距；USB 口朝板下边） |
| 显示屏 | **1.3 寸 128×64 I²C OLED**（SSD1315 驱动，兼容 SSD1306，地址 `0x3C`）4P 插座 U2：`1=GND 2=3V3 3=SCL 4=SDA` |
| 音频 | **DFPlayer Mini** 模块座 J2 + J3（两条 1×8 排母，列距 600mil）；喇叭 2P 排针 J6（无极性） |
| 时钟 | **DS3231 RTC** 模块 1×6 插座 J4（纵放）：`32K/SQW/SCL/SDA/3V3/GND`，前两脚悬空 |
| 人体感应 | **HC-SR501 PIR** 1×3 排针 J5：`3V3 / GND / OUT` |
| 光照（预留） | **GL5528 光敏电阻 R1**（直插）+ **10K 贴片 R2**（0805）分压 → `LUX` → GPIO1；V1.0 固件未启用 |
| 灯带 | 3P 排针 D1：`5V / DIN / GND`，接 3 线 WS2812B 灯带（固件 `LED_COUNT = 12`） |
| 电源输入 | **KF301-2P 螺钉端子 J7**（焊盘间距 5.0mm，`5V IN` / `GND`）；外部 5V 适配器，或 3 串 18650 经 XL4015 降到 5V 后接入 |
| PCB | **86.8 × 69.6 mm**（3419 × 2741 mil），2 层，双面 GND 铺铜，无安装孔（靠外壳四角限位柱卡住） |
| 开源许可 | MIT |

> 设计版本 V1.0，与板面丝印 `RESTLIGHT V1.0` 一致。

## 引脚映射（固件 ↔ 硬件）

除光敏外，`src/main.cpp` 中所有 GPIO 与原理图网络、PCB 焊盘逐脚核对一致；光敏为预留接口，见下表与 R1/R2 说明。ESP32-C3 Super Mini 的 16 个物理脚定义见下表。

| 功能 | 固件宏 / GPIO | J1 物理脚 | 网络名 | 板上去向 |
| --- | --- | --- | --- | --- |
| OLED + RTC 的 I²C 数据 | `I2C_SDA` / **GPIO8** | pin 4 | `SDA` | U2.4（OLED SDA）+ J4.4（RTC SDA） |
| OLED + RTC 的 I²C 时钟 | `I2C_SCL` / **GPIO7** | pin 3 | `SCL` | U2.3（OLED SCL）+ J4.3（RTC SCL） |
| WS2812B 灯带数据 | `LED_PIN` / **GPIO6** | pin 2 | `LED_DIN` | D1.2（DIN） |
| 光敏分压中点（预留） | 板上 **GPIO1**（ADC1_CH1）；V1.0 固件 `LDR_PIN=5` 未启用 | pin 10 | `LUX` | R1.2 / R2.1 |
| DFPlayer RX（ESP 发送） | `MP3_UART_TX` / **GPIO3** | pin 12 | `MP3_TX` | J2.2（模块 2 脚 RX） |
| DFPlayer TX（ESP 接收） | `MP3_UART_RX` / **GPIO10** | pin 6 | `MP3_RX` | J2.3（模块 3 脚 TX） |
| PIR 输出 | `PIR_PIN` / **GPIO4** | pin 13 | `PIR_OUT` | J5.3（OUT） |
| 3.3V 电源 | — | pin 14 | `+3V3` | J2.1 / U2.2 / J4.5 / J5.1 / R1.1 |
| 5V 电源 | — | pin 16 | `+5V` | J7.1 / D1.1 |
| 地 | — | pin 15 | `GND` | J7.2 / J2.7 / J3.2 / U2.1 / J4.6 / J5.2 / R2.2 / D1.3 |

- 未接器件：J1 pin 1（GPIO5，V1.0 固件 `LDR_PIN=5` 在读它，ADC2 与 Wi-Fi 冲突）、pin 5（GPIO9）、pin 7（GPIO20）、pin 8（GPIO21）、pin 9（GPIO0）、pin 11（GPIO2）。
- **光敏预留 GPIO1 的原因**：ESP32-C3 的 ADC2 只有 GPIO5 一个通道且与 Wi-Fi 共用；本项目全程 SoftAP，GPIO5 读数恒为 0。板上故把分压接到 GPIO1（ADC1_CH1，也不选 strapping 脚 GPIO2）留给后续升级。但 V1.0 交付固件为回退后的稳定版，仍按 `LDR_PIN=5` 读取，因此光照值恒 0、起夜判断实际只靠 PIR；启用光敏属于后续升级，不在 V1.0 范围。
- **为什么 DFPlayer 用 GPIO3/GPIO10**：接 UART1（`HardwareSerial(1)`），避开 UART0 的 GPIO20/21（被板载 USB 串口占用，会乱码并干扰下载）。

## 各模块座与器件说明

### J1 — ESP32-C3 Super Mini 座（2 × 8 母座，600mil 列距）

- 焊盘坐标：左列 x=800mil、右列 x=1400mil；每列 8 脚，100mil 间距，y=1000…1700mil。
- **pin 1 / pin 16 同在 y=1700mil 一端（USB 端，板下边）**，丝印 `USB` 标在下方。
- 丝印：左列 `IO6 / IO7 / IO8 / IO10`，右列 `IO1 / IO3 / IO4 / 3V3 / GND / 5V`。
- 插装方向：**USB 口朝板下边（J7 电源端子一侧）**，插反会把 5V 灌进 IO 脚，上电即烧。
- 3V3 由 Super Mini 板载 LDO 从 5V 产生（pin 14 输出），再由本板分给各模块。

### J2 + J3 — DFPlayer Mini 座（1×8 + 1×8 排母，列距 600mil）

模块按 pin 1 对 J2.1 插入：上排（J2，y=550mil）自左向右为模块 1→8 脚，下排（J3，y=1150mil）自左向右为模块 **16→9 脚**（丝印 `DFPLAYER`、`VCC`、`1`）。

| 座.脚 | 网络 | DFPlayer 模块脚 | 说明 |
| --- | --- | --- | --- |
| J2.1 | `+3V3` | 1 VCC | 模块用 3.3V 供电（与实测面包板接法一致） |
| J2.2 | `MP3_TX` | 2 RX | 接 ESP GPIO3（UART1 TX） |
| J2.3 | `MP3_RX` | 3 TX | 接 ESP GPIO10（UART1 RX） |
| J2.4 / J2.5 | — | 4 DAC_R / 5 DAC_L | 悬空（不用线路输出） |
| J2.6 | `SPK2` | 6 SPK2 | → J6.2 |
| J2.7 | `GND` | 7 GND | 电源地（模块主要接地脚） |
| J2.8 | `SPK1` | 8 SPK1 | → J6.1 |
| J3.1 | — | 16 BUSY | 悬空（兼容版 DFPlayer 不回 ACK，固件用 5 分钟定时兜底） |
| J3.2 | `GND` | **15 USB-**（误接，见下方勘误） | 见"已知勘误" |
| J3.3…J3.8 | — | 14 USB+ / 13 ADKEY2 / 12 ADKEY1 / 11 IO2 / 10 GND / 9 IO1 | 全部悬空，勿外接（尤其 ADKEY1 碰 GND 会触发上电自动播放） |

> ### ⚠ 已知勘误（V1.0 实板）
> 下排 J3 的引脚顺序是 J3.1…J3.8 ↔ 模块 16…9 脚，所以模块 **10 脚 GND 实际落在 J3.7**，而板上把 `GND` 接到了 **J3.2（模块 15 脚 USB-）**。
> 实板仍可正常工作：① 模块 7 脚 GND 已由 J2.7 可靠接地；② USB- 接地只影响不用的 USB 功能。
> 如需严格修正：J3.7 飞线到 GND；下一版把 GND 从 J3.2 移到 J3.7。

- 固件用兼容版 DFPlayer：`myDFPlayer.begin(mp3Serial, false, false)`（**不启用 ACK 等待**），`readFileCounts()` 永远读不到，屏幕/网页不要依赖它。
- TF 卡槽朝板外（模块正插时卡槽在上方/外侧），方便换卡；SD 卡放 `0001.mp3`（助眠）与 `0002.mp3`（唤醒）。

### U2 — 1.3 寸 128×64 OLED 座（1×4 母座）

- 焊盘 x=2547 / 2647 / 2747 / 2847 mil，y=2639mil（横向一排，屏体向上覆盖板中央）：
  `1=GND  2=+3V3  3=SCL  4=SDA`。
- 模块外形约 35.5 × 33 mm，占位 x≈2001…3399、y≈1419…2741mil，区域内无其它器件。
- 该 OLED 为 **SSD1315** 驱动（寄存器兼容 SSD1306，但初始化时序不同），固件用 `U8G2_SSD1315_128X64_NONAME_F_HW_I2C` 默认构造，并在 `setup()` 中调用 `Wire.begin(I2C_SDA=8, I2C_SCL=7)` 指定引脚。
- 板上该座旁**未印引脚名丝印**，插装前请核对模块自带丝印是否为 `GND / VCC / SCL / SDA`，顺序不同请勿直插。

### J4 — DS3231 RTC 座（1×6 母座，纵向）

- 焊盘 x=3670mil，y=1900…2400mil（每脚 100mil），丝印 `RTC` 及 `32K / SQW / SCL / SDA / 3V3 / GND`：

| J4.脚 | 网络 | DS3231 模块脚 |
| --- | --- | --- |
| 1 | —（悬空） | 32K |
| 2 | —（悬空） | SQW |
| 3 | `SCL` | SCL |
| 4 | `SDA` | SDA |
| 5 | `+3V3` | VCC |
| 6 | `GND` | GND |

### J5 — HC-SR501 PIR 座（1×3 排针）

- 焊盘 (3500, 1550) `+3V3`、 (3600, 1550) `GND`、 (3700, 1550) `PIR_OUT` → J1.13。
- ⚠ **与常见 HC-SR501 顺序不一致**：常见模块丝印为 `VCC / OUT / GND`（左正、中输出、右负），而板上 J5 是 `3V3 / GND / OUT`，中间与右边正好反了。直插会把 OUT 拉到地，导致 PIR 不灵敏/起夜不计数。请用杜邦线交叉：模块 VCC→J5.1（3V3，也可直接飞 5V 提高灵敏度）、模块 OUT→J5.3（GPIO4）、模块 GND→J5.2（GND），共地不变。上电后 HC-SR501 需约 30–60 秒稳定，延时电位器逆时针拧到底；板上座旁未印引脚名丝印。

### J6 — 喇叭座（1×2 排针）

- 焊盘 (3550, 950) `SPK1`、 (3650, 950) `SPK2`，接 DFPlayer 的 SPK1/SPK2，直接驱动 ≤3W 喇叭；无极性，两根线随意插。

### D1 — WS2812B 灯带座（1×3 排针）

- 焊盘 (3350, 400) `+5V`、 (3450, 400) `LED_DIN`、 (3550, 400) `GND`；丝印 `5V DIN GND`。
- 接 3 线 WS2812B/兼容灯带，固件驱动 **GPIO6**、`LED_COUNT = 12`。

### J7 — 电源输入（KF301-2P 螺钉端子）

- 焊盘 (700, 2400) `+5V`、 (897, 2400) `GND`；丝印 `5V IN`、`GND`。焊盘间距 5.0mm（KF301 标准 5.08mm，可正常拧入）。

### R1 / R2 — 光敏分压

- 分压链（预留）：`+3V3 → R1（GL5528 光敏，直插）→ LUX（GPIO1）→ R2（10K，0805 贴片）→ GND`。
- R1 焊盘 (800, 400)：1 脚(733) `+3V3`、2 脚(867) `LUX`；R2 焊盘 (1300, 400)：1 脚(1261) `LUX`、2 脚(1339) `GND`。
- 越暗 → 光敏阻值越大 → 中点电压越低 → `analogRead` 越小。
- **V1.0 固件未启用光敏**：`LDR_PIN=5` 与 Wi-Fi 的 ADC2 冲突，读数恒 0，起夜判断实际只靠 PIR；R1/R2 可在后续升级启用 GPIO1 时使用。R1 为裸元件直焊，不用排母。

## 电源说明（重要）

- 板上**没有 LDO、没有降压模块**：唯一电源入口是 J7 的 `+5V / GND`，5V 直接送到 ESP32 的 5V 脚（板载 LDO 产生 3V3）、灯带 D1.1，以及 3V3 网络（经 Super Mini 的 3V3 输出脚回到各模块）。
- **严禁把 3 串 18650（标称 11.1V，满电 12.6V）直接接 J7！** 必须先经 XL4015 降压模块调到 **5.0V**，万用表确认输出 5V 后再接 J7；建议 5V/2A 及以上供电。
- 灯带满载风险：12 颗 WS2812B 全白约 60mA/颗 → 峰值约 720mA，且 D1 的 +5V 与 ESP32 共网，板上 +5V 走线宽 20mil。**V1.0 固件未做亮度限制**，长时间满亮可能拉低 5V 导致 ESP32 复位；避免持续全白，或给灯带单独 5V 供电并共地。
- 各模块供电：OLED / RTC / PIR / DFPlayer 全部 `+3V3`；灯带 `+5V`；ESP32 `5V`。

## 外壳（3D 打印，`hardware/enclosure/`）

| 参数 | 数值 |
| --- | --- |
| 外形 / 壁厚 | 92 × 75 × 48 mm，壁厚 2 mm（两件套：底壳 Z 0–28，上盖 Z 24–48，套叠 4 mm） |
| 电池仓 | 腔体 76.5 × 51.5 × 20 mm，放 3 节 18650 电池盒（约 76 × 51 × 19 mm）；左壁 Y 8–18 出线槽；隔板左下 14 × 26 mm 走线缺口 |
| PCB 内腔 | 88 × 71 mm，四角 4 × 4 × 4 mm 限位柱（PCB 无安装孔，靠柱卡住） |
| 上盖开窗 | OLED（X 40–70, Y 12–30）、PIR 菲涅尔窗（X 52–72, Y 24–44）、光敏透光窗（X 3–11, Y 59–67） |
| 侧壁开槽 | 左壁：KF301 电源（Y 8–18，上盖）+ USB（Y 34–46）；右壁：灯带出线（Y 59–69） |
| 打印参数 | PLA，0.2 mm 层高，20% 填充；底壳与上盖分开打印 |

- 开窗/出线槽是按 PCB 元件坐标估算的，打印前请与实物比对（尤其 PIR 朝向、USB 方向）微调。
- 电池开关若串在线上，外壳未开开关孔（开关放壳外）；PLA 不阻燃，锂电池请加保护板并按 5V 输出端使用。

## 验证状态

- **原理图 P1**：11 个器件、12 个网络（`+5V +3V3 GND SCL SDA LED_DIN MP3_TX MP3_RX SPK1 SPK2 PIR_OUT LUX`）；官方 `sch drc` 通过，0 违规。
- **PCB**：官方 `pcb drc` **passed，0 违规**；2 层板，自动布线 63 段走线、0 过孔；双面 GND 铺铜；11 个器件外框 0 重叠。
- **固件对表（V1.0 交付版）**：`I2C_SDA 8 / I2C_SCL 7 / LED_PIN 6 / MP3_UART_RX 10 / MP3_UART_TX 3 / PIR_PIN 4 / LDR_PIN 5` 与 `src/main.cpp` 一致；板上 GPIO1 为光敏预留、未启用。
- 已按本版打样装配，固件在本版硬件上已跑通网页、OLED、DFPlayer、PIR、灯带；PIR 按上方交叉接法用杜邦线连接。

## 设计文件

| 文件 | 说明 |
| --- | --- |
| [`schematic_P1.svg`](schematic_P1.svg) | 原理图（P1，11 器件，V1.0） |
| [`pcb_layout.svg`](pcb_layout.svg) / [`pcb_top.png`](pcb_top.png) | PCB 布局图 / 顶层预览（V1.0） |
| [`assembly.png`](assembly.png) | 插装示意：9 个模块位 + 规格表（含"USB 看丝印""5V 电源 3 不要"提示） |
| [`PARTS_AND_PINS.md`](PARTS_AND_PINS.md) | 器件库身份、逐脚网络、布局坐标、丝印清单 |
| [`DESIGN_BRIEF.md`](DESIGN_BRIEF.md) | 设计需求、网表、原理图分块、迭代记录 |
| [`enclosure/`](enclosure/) | 3D 打印外壳 STL（`RestLight_Top.stl`、`RestLight_Bottom.stl`） |

EDA 工程在嘉立创 EDA Pro 中，工程名 `RestLight`（GitHub 仓库名 `restlight-smart-sleep-light`）。
固件内热点名 / 网页标题仍是 `RestLight`，未随仓库名改名。

## 实板排障速查

PIR 三脚接反、RTC 插反拉死 3V3、烧录时 USB 与电池不可同时开、XL4015 显示 4.8V 倒灌、光照恒 0 等实板问题的处理表，见根目录 [`README_CN.md`](../README_CN.md)「实板排障速查」与 [`DEBUG_LOG.md`](../DEBUG_LOG.md)。

## 开源许可

MIT License，与项目主体一致。
