#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <U8g2lib.h>
#include <Adafruit_NeoPixel.h>
#include <DFRobotDFPlayerMini.h>
#include <RTClib.h>
#include <Preferences.h>

// --- 引脚定义 ---
#define I2C_SDA 8   // 与实际接线一致：SDA=GPIO8 SCL=GPIO7
#define I2C_SCL 7
#define LED_PIN 6
#define LED_COUNT 12
// DFPlayer 走 UART1 干净脚
#define MP3_UART_RX 10  // UART1 RX ← 接 DFPlayer 的 TX
#define MP3_UART_TX 3   // UART1 TX → 接 DFPlayer 的 RX
HardwareSerial mp3Serial(1);   // ESP32-C3 的 UART1，可映射到任意 GPIO
#define PIR_PIN 4
// 光敏必须接 ADC1（GPIO0~GPIO4）。GPIO5 属于 ADC2，与 WiFi 共用，
// WiFi 开启（本项目全程 AP 模式）时读取会失败、常见恒为 0 —— 那就永远判成"天黑"。
#define LDR_PIN 1
#define LUX_NIGHT_TH 1500   // 光照低于此值判为天黑（LDR 上拉，越暗读数越小）
#define LDR_DEMO_BYPASS 1   // 1=忽略光照条件（光敏未焊时的演示模式）；焊好光敏后改 0

// --- 定时自动切换（可在网页上改，也可改这里的默认值）---
int autoSleepH = 22;   // 晚上 22:00 自动进助眠
int autoSleepM = 0;
int autoWakeH  = 7;    // 早上 07:00 自动进唤醒
int autoWakeM  = 0;
#define SCHEDULE_CHECK_MS 15000  // 每 15 秒查一次时钟

// --- 网络配置 ---
const char* ssid = "RestLight";
const char* password = "12345678";
WebServer server(80);

// --- 硬件对象 ---
// SSD1315 专用驱动，硬件I2C
// 必须显式传 SCL/SDA：否则 u8g2.begin() 会调用无参 Wire.begin()，
// 把引脚重置为 ESP32-C3 默认的 SDA=8/SCL=9（板上 SCL 实际接 GPIO7），OLED 不亮。
U8G2_SSD1315_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE, I2C_SCL, I2C_SDA);
Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);
DFRobotDFPlayerMini myDFPlayer;
RTC_DS3231 rtc; // 时钟对象

// --- 系统状态枚举 ---
enum SystemMode {
  MODE_IDLE,      // 待机
  MODE_SLEEP,     // 助眠
  MODE_WAKE,      // 唤醒
  MODE_NIGHT      // 夜间起夜(自动触发)
};
SystemMode currentMode = MODE_IDLE;
bool isAutoNightMode = false; // 是否开启了起夜监控
bool rtcOK = true;   // RTC 初始化状态
bool apOK = false;   // WiFi AP 启动状态
const char* lastMp3Cmd = "-";  // 屏幕诊断：最后发出的命令
volatile int pendingMode = -1;  // -1=无 0=助眠 1=唤醒 2=起夜 3=关闭
// 起夜灯非阻塞状态机
bool nightLightOn = false;
unsigned long nightLightStart = 0;
const unsigned long NIGHT_LIGHT_MS = 5000;

// 起夜灯冷却：熄灭后再等这么久才允许重新触发。
// 不加冷却的话，人站在 PIR 感应区里不动，灯会每 5 秒反复点亮。
bool nightCooling = false;
unsigned long nightCoolStart = 0;
const unsigned long NIGHT_COOLDOWN_MS = 20000;   // 熄灭后 20 秒冷却

// 助眠模式自动转入起夜监控：歌放完（约一首歌时长）后开始守夜。
// DFPlayer 兼容版无 ACK、BUSY 脚又悬空，读不到"播放结束"，所以用时间兜底。
const unsigned long SLEEP_TO_NIGHT_MS = 5UL * 60UL * 1000UL;  // 5 分钟，可按歌曲长度改
unsigned long sleepModeStartMs = 0;
bool sleepAutoSwitched = false;
// 定时自动切换：记录今天是否已触发，防止一分钟内重复触发
int lastAutoSleepDay = -1;
int lastAutoWakeDay  = -1;
// 时间字符串缓存（由 RTC 读取，供屏幕与网页共用）
char dateStr[16] = "--/--";
char weekStr[12] = "---";

// --- 灯带节奏动画（非阻塞，millis 驱动）---
// 每 30ms 刷新一次灯效，绝不 delay，保证网页响应
unsigned long lastLedFrame = 0;
const unsigned long LED_FRAME_MS = 30;

// --- 起夜事件记录（毕设数据可视化）---
// 用 NVS 持久化存储，掉电不丢；最多存 60 条，超出后丢弃最早的
#define MAX_NIGHT_EVENTS 60
struct NightEvent {
  uint16_t y;   // 年
  uint8_t mo;   // 月
  uint8_t d;    // 日
  uint8_t h;    // 时
  uint8_t mi;   // 分
};
NightEvent nightLog[MAX_NIGHT_EVENTS];
int nightLogCount = 0;
int nightLogHead = 0;        // 环形缓冲写指针
Preferences prefs;           // NVS 持久化
unsigned long lastNightRecMs = 0;           // 上次记录时间戳（防重复）
const unsigned long NIGHT_REC_GAP_MS = 30000; // 30 秒内不重复记同一次起夜

// --- 睡眠体动采集 & 睡眠评分（毕设睡眠分析）---
// PIR 上升沿(LOW→HIGH)算一次体动，按小时分桶；只有助眠/起夜模式下才采集
#define MOTION_HOURS 24
uint16_t motionByHour[MOTION_HOURS];          // 每小时体动次数
uint32_t motionTotal = 0;                     // 本次睡眠会话总体动次数
bool lastPirState = false;                    // PIR 上一次电平，用于上升沿检测
unsigned long lastMotionMs = 0;               // 上次体动时刻（2s 去抖）
const unsigned long MOTION_GAP_MS = 2000;     // 2 秒内不重复计一次体动
bool motionDirty = false;                     // 有未落盘改动
unsigned long lastMotionSaveMs = 0;           // 上次落盘时刻
const unsigned long MOTION_SAVE_GAP_MS = 60000; // 每 60 秒落盘一次，减少 flash 擦写

// 睡眠会话：进入助眠才算开始，唤醒/关闭结束
bool sleepSessionActive = false;              // 会话进行中
bool sessionHasData = false;                  // 有可展示的会话数据
unsigned long sessionStartMs = 0;             // 会话开始（millis）
uint32_t sessionDurationMin = 0;              // 会话时长（分钟）
uint8_t sessionStartH = 0, sessionStartMi = 0;
int sessionNightEvents = 0;                   // 会话内起夜次数

// 前向声明（模式动作里会用到，定义在后面）
void startSleepSession();
void endSleepSession();
void saveMotionData();

// --- 内嵌网页 (Web App) ---
const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>RestLight 智能睡眠管家</title>
<style>
  * { box-sizing: border-box; -webkit-tap-highlight-color: transparent; }
  body {
    margin: 0; padding: 28px 16px 40px;
    font-family: -apple-system, "PingFang SC", "Microsoft YaHei", Arial, sans-serif;
    background: linear-gradient(160deg, #0f2027 0%, #203a43 45%, #2c5364 100%);
    background-attachment: fixed;
    color: #eef6f7; min-height: 100vh; text-align: center;
  }
  .wrap { max-width: 420px; margin: 0 auto; }
  .hero { margin-bottom: 26px; }
  .moon {
    width: 66px; height: 66px; margin: 0 auto 14px; border-radius: 50%;
    background: radial-gradient(circle at 35% 30%, #fff8d6, #ffd76e 55%, #f5a623);
    box-shadow: 0 0 36px rgba(255, 215, 110, .45);
    display: flex; align-items: center; justify-content: center; font-size: 30px;
  }
  h1 { font-size: 21px; margin: 0 0 6px; font-weight: 600; letter-spacing: 1px; }
  .subtitle { font-size: 12px; color: #9fc0c7; margin: 0; }
  .card {
    background: rgba(255,255,255,.07); border: 1px solid rgba(255,255,255,.13);
    border-radius: 20px; padding: 18px 16px; margin-bottom: 22px;
    backdrop-filter: blur(6px); box-shadow: 0 8px 24px rgba(0,0,0,.25);
  }
  .clock { font-size: 40px; font-weight: 300; letter-spacing: 2px; line-height: 1.1; }
  .clock-date { font-size: 13px; color: #b6d2d7; margin-top: 4px; }
  .greet { font-size: 14px; color: #ffd76e; margin-top: 10px; min-height: 18px; }
  .sync-btn {
    display: inline-block; margin-top: 10px; font-size: 12px; color: #9fc0c7;
    border: 1px solid rgba(255,255,255,.18); padding: 6px 16px; border-radius: 20px;
    cursor: pointer; transition: transform .12s, background .2s, color .2s;
  }
  .sync-btn:active { transform: scale(.95); background: rgba(255,215,110,.15); color: #ffd76e; }
  .sched-card { margin-bottom: 22px; }
  .sched-title { font-size: 13px; color: #9fc0c7; margin-bottom: 14px; text-align: left; letter-spacing: .5px; }
  .sched-row { display: flex; align-items: center; justify-content: space-between; margin-bottom: 12px; gap: 10px; }
  .sched-row:last-child { margin-bottom: 0; }
  .sched-label { font-size: 13px; color: #d7e7ea; flex: 0 0 auto; width: 88px; text-align: left; }
  .time-inputs { display: flex; align-items: center; gap: 6px; flex: 1; justify-content: flex-end; }
  .time-inputs input {
    width: 48px; padding: 8px 6px; text-align: center; font-size: 15px;
    color: #eef6f7; background: rgba(0,0,0,.3); border: 1px solid rgba(255,255,255,.18);
    border-radius: 10px; outline: none;
  }
  .time-inputs input:focus { border-color: #ffd76e; }
  .colon { color: #8fb0b7; font-size: 15px; }
  .save-btn {
    width: 100%; margin-top: 4px; padding: 11px; border-radius: 12px;
    border: 1px solid rgba(255,215,110,.5); background: rgba(255,215,110,.12);
    color: #ffd76e; font-size: 14px; font-weight: 600; cursor: pointer;
    transition: transform .12s, background .2s;
  }
  .save-btn:active { transform: scale(.97); background: rgba(255,215,110,.25); }
  .status-row {
    display: flex; justify-content: space-around; margin-top: 16px;
    padding-top: 14px; border-top: 1px solid rgba(255,255,255,.12);
  }
  .stat { flex: 1; }
  .stat .k { font-size: 11px; color: #8fb0b7; }
  .stat .v { font-size: 14px; margin-top: 4px; color: #eef6f7; }
  .btn {
    display: block; width: 100%; border: 1px solid rgba(255,255,255,.16);
    border-radius: 16px; padding: 15px 18px; margin-bottom: 13px;
    font-size: 15px; text-align: left; color: #eef6f7; cursor: pointer;
    background: rgba(255,255,255,.06); transition: transform .12s, background .2s, border-color .2s;
    display: flex; align-items: center; gap: 14px;
  }
  .btn:active { transform: scale(.97); }
  .btn .ico {
    width: 38px; height: 38px; border-radius: 12px; flex: 0 0 38px;
    display: flex; align-items: center; justify-content: center; font-size: 20px;
  }
  .btn .txt { flex: 1; }
  .btn .txt .t { font-size: 15px; font-weight: 600; }
  .btn .txt .d { font-size: 12px; color: #9fc0c7; margin-top: 3px; }
  .btn .tag {
    font-size: 10px; padding: 3px 8px; border-radius: 20px;
    border: 1px solid rgba(255,255,255,.2); color: #9fc0c7;
  }
  .btn.active .tag { background: #ffd76e; color: #203a43; border-color: #ffd76e; font-weight: 700; }
  .sleep .ico { background: linear-gradient(135deg,#ff9a44,#fc6076); }
  .wake  .ico { background: linear-gradient(135deg,#ffd76e,#f5a623); }
  .night .ico { background: linear-gradient(135deg,#4facfe,#00f2fe); }
  .off   .ico { background: linear-gradient(135deg,#8e9eab,#eef2f3); }
  .hist-head { display:flex; align-items:center; justify-content:space-between; margin-bottom: 12px; }
  .sched-title { margin-bottom: 0; }
  .clear-log {
    font-size: 11px; color: #9fc0c7; border: 1px solid rgba(255,255,255,.18);
    padding: 5px 12px; border-radius: 16px; cursor: pointer; background: transparent;
    transition: transform .12s, color .2s, border-color .2s;
  }
  .clear-log:active { transform: scale(.95); color: #ffd76e; border-color: #ffd76e; }
  .reset-hint {
    font-size: 10px; color: #7d9ba2; line-height: 1.45;
    text-align: right; margin: -8px 0 12px; letter-spacing: .2px;
  }
  .hist-sub { font-size: 10px; color: #7d9ba2; margin-top: 3px; letter-spacing: .2px; }
  .hist-summary { display:flex; justify-content:space-around; margin-bottom: 14px; }
  .hist-summary .stat .v { font-size: 18px; color: #ffd76e; }
  .hist-summary .stat .v.small { font-size: 14px; }
  #chart, #sleepChart { width: 100%; overflow-x: auto; }
  #chart svg, #sleepChart svg { display: block; margin: 0 auto; max-width: 100%; height: auto; }
  .hist-empty { font-size: 12px; color: #8fb0b7; padding: 18px 0; }
  .chart-xlabel { font-size: 9px; fill: #8fb0b7; }
  .chart-num { font-size: 10px; fill: #ffd76e; }
  .score-wrap { display: flex; align-items: center; gap: 16px; margin-bottom: 14px; }
  .score-ring {
    position: relative; width: 84px; height: 84px; flex: 0 0 84px; border-radius: 50%;
    display: flex; flex-direction: column; align-items: center; justify-content: center;
    background: radial-gradient(circle, rgba(255,215,110,.14), rgba(255,215,110,.03) 70%);
    border: 2px solid rgba(255,215,110,.45);
  }
  .score-ring .num { font-size: 27px; font-weight: 600; color: #ffd76e; line-height: 1; }
  .score-ring .unit { font-size: 10px; color: #9fc0c7; margin-top: 2px; }
  .score-info { flex: 1; text-align: left; }
  .score-grade { font-size: 16px; font-weight: 600; color: #eef6f7; margin-bottom: 5px; }
  .score-desc { font-size: 11px; color: #9fc0c7; line-height: 1.5; }
  .score-bar-wrap { margin-bottom: 16px; }
  .score-bar-bg {
    height: 8px; border-radius: 6px; background: rgba(255,255,255,.1); overflow: hidden;
  }
  .score-bar-fill {
    height: 100%; border-radius: 6px; width: 0;
    background: linear-gradient(90deg, #fc6076, #ff9a44 45%, #ffd76e 75%, #7ee787);
    transition: width .6s ease;
  }
  .sleep-stats { display: flex; justify-content: space-around; margin-bottom: 14px; }
  .sleep-stats .stat .v { font-size: 17px; color: #eef6f7; }
  .sleep-stats .stat .k { font-size: 11px; color: #8fb0b7; }
  .sleep-hint { font-size: 10px; color: #7d9ba2; margin-top: 8px; line-height: 1.5; }
  .footer { font-size: 11px; color: #7d9ba2; margin-top: 24px; }
  .toast {
    position: fixed; left: 50%; bottom: 30px; transform: translateX(-50%) translateY(20px);
    background: rgba(15,32,39,.95); border: 1px solid rgba(255,215,110,.4);
    color: #ffd76e; padding: 10px 20px; border-radius: 30px; font-size: 13px;
    opacity: 0; transition: opacity .25s, transform .25s; pointer-events: none;
  }
  .toast.show { opacity: 1; transform: translateX(-50%) translateY(0); }
</style>
</head>
<body>
  <div class="wrap">
    <div class="hero">
      <div class="moon">☾</div>
      <h1>RestLight 智能睡眠管家</h1>
      <p class="subtitle">光随心动，夜有归处</p>
    </div>

    <div class="card">
      <div class="clock" id="clock">--:--</div>
      <div class="clock-date" id="date">正在同步时间…</div>
      <div class="greet" id="greet"></div>
      <div><span class="sync-btn" onclick="syncTime()">⟳ 一键校准时间</span></div>
      <div class="status-row">
        <div class="stat"><div class="k">当前模式</div><div class="v" id="mode">待机中</div></div>
        <div class="stat"><div class="k">光照值</div><div class="v" id="lux">--</div></div>
        <div class="stat"><div class="k">在线设备</div><div class="v" id="clients">0</div></div>
        <div class="stat"><div class="k">音乐指令</div><div class="v" id="cmd">-</div></div>
      </div>
    </div>

    <div class="card sched-card">
      <div class="sched-title">⏰ 定时自动切换</div>
      <div class="sched-row">
        <div class="sched-label">助眠时间</div>
        <div class="time-inputs">
          <input type="number" id="sh" min="0" max="23" placeholder="22">
          <span class="colon">:</span>
          <input type="number" id="sm" min="0" max="59" placeholder="00">
        </div>
      </div>
      <div class="sched-row">
        <div class="sched-label">唤醒时间</div>
        <div class="time-inputs">
          <input type="number" id="wh" min="0" max="23" placeholder="07">
          <span class="colon">:</span>
          <input type="number" id="wm" min="0" max="59" placeholder="00">
        </div>
      </div>
      <button class="save-btn" onclick="saveSched()">保存定时设置</button>
    </div>

    <div class="card sched-card">
      <div class="hist-head">
        <div class="sched-title">💤 睡眠质量分析</div>
        <button class="clear-log" onclick="clearSleep()">重置</button>
      </div>
      <div class="reset-hint">仅清除本机的睡眠与起夜记录，不影响时钟与定时设置</div>
      <div class="score-wrap">
        <div class="score-ring">
          <div class="num" id="sScore">--</div>
          <div class="unit">分</div>
        </div>
        <div class="score-info">
          <div class="score-grade" id="sGrade">未开始</div>
          <div class="score-desc" id="sDesc">开启助眠/起夜监控后会自动记录体动</div>
        </div>
      </div>
      <div class="score-bar-wrap">
        <div class="score-bar-bg"><div class="score-bar-fill" id="sBar"></div></div>
      </div>
      <div class="sleep-stats">
        <div class="stat"><div class="v" id="sMotion">0</div><div class="k">夜间体动</div></div>
        <div class="stat"><div class="v" id="sNight">0</div><div class="k">起夜次数</div></div>
        <div class="stat"><div class="v" id="sDur">0</div><div class="k">时长(分)</div></div>
      </div>
      <div class="sched-title" style="margin-top:6px;">体动分布（按小时）</div>
      <div id="sleepChart"><div class="hist-empty">暂无体动数据</div></div>
      <div class="sleep-hint">评分 = 100 − 体动扣分 − 起夜扣分 − 时长偏差扣分</div>
    </div>

    <div class="card sched-card">
      <div class="hist-head">
        <div>
          <div class="sched-title">📊 本夜起夜记录</div>
          <div class="hist-sub">统计范围：最近 12 小时（跨零点自动衔接）</div>
        </div>
        <button class="clear-log" onclick="clearLog()">清空</button>
      </div>
      <div class="hist-summary">
        <div class="stat"><div class="k">本夜起夜次数</div><div class="v" id="hTotal">0</div></div>
        <div class="stat"><div class="k">最近一次</div><div class="v small" id="hLast">--:--</div></div>
      </div>
      <div id="chart"><div class="hist-empty">本夜暂无记录，开启起夜监控后自动统计</div></div>
    </div>

    <button class="btn sleep" id="btn0" onclick="sendCmd('/sleep',0)">
      <span class="ico">🌙</span>
      <span class="txt"><div class="t">开启助眠模式</div><div class="d">呼吸暖光 + 《答案》</div></span>
      <span class="tag">助眠</span>
    </button>
    <button class="btn wake" id="btn1" onclick="sendCmd('/wake',1)">
      <span class="ico">☀️</span>
      <span class="txt"><div class="t">早安唤醒模式</div><div class="d">律动光 + 《Love Story》</div></span>
      <span class="tag">唤醒</span>
    </button>
    <button class="btn night" id="btn2" onclick="sendCmd('/night',2)">
      <span class="ico">✨</span>
      <span class="txt"><div class="t">开启夜间起夜监控</div><div class="d">感应到人，柔光亮 5 秒</div></span>
      <span class="tag">起夜</span>
    </button>
    <button class="btn off" id="btn3" onclick="sendCmd('/off',3)">
      <span class="ico">⏻</span>
      <span class="txt"><div class="t">关闭所有</div><div class="d">熄灯并停止音乐</div></span>
      <span class="tag">关闭</span>
    </button>

    <div class="footer">RestLight · ESP32-C3 · 本地热点直连</div>
  </div>

  <div class="toast" id="toast">指令已发送</div>

  <script>
    var modeNames = ["待机中", "助眠模式", "唤醒模式", "起夜监控"];
    function toast(msg) {
      var t = document.getElementById('toast');
      t.textContent = msg; t.classList.add('show');
      clearTimeout(window._tt);
      window._tt = setTimeout(function(){ t.classList.remove('show'); }, 1500);
    }
    function sendCmd(url, idx) {
      fetch(url);
      toast("已发送 · " + modeNames[idx]);
      for (var i = 0; i < 4; i++)
        document.getElementById('btn' + i).classList.toggle('active', i === idx);
    }
    function syncTime() {
      var n = new Date();
      var url = '/settime?y=' + n.getFullYear() +
                '&mo=' + (n.getMonth() + 1) +
                '&d=' + n.getDate() +
                '&h=' + n.getHours() +
                '&mi=' + n.getMinutes() +
                '&s=' + n.getSeconds();
      fetch(url).then(function(r){ return r.text(); }).then(function(t){
        toast(t === 'OK' ? '时间已校准 ✓' : '校准失败：时钟未接');
        refresh();
      }).catch(function(){ toast('校准失败'); });
    }
    function refresh() {
      fetch('/status').then(function(r){ return r.json(); }).then(function(d){
        document.getElementById('mode').textContent = modeNames[d.mode] || '待机中';
        document.getElementById('clients').textContent = d.clients;
        document.getElementById('cmd').textContent = d.cmd;
        document.getElementById('clock').textContent = d.time;
        document.getElementById('date').textContent = d.date;
        document.getElementById('greet').textContent = d.greet;
        document.getElementById('lux').textContent = d.lux;
        var sh = document.getElementById('sh');
        if (!sh.dataset.touched) {
          sh.value = d.sh; document.getElementById('sm').value = d.sm;
          document.getElementById('wh').value = d.wh; document.getElementById('wm').value = d.wm;
        }
        for (var i = 0; i < 4; i++)
          document.getElementById('btn' + i).classList.toggle('active', i === d.mode);
      }).catch(function(){});
    }
    // ===== 起夜记录：原生 SVG 柱状图（不依赖外网）=====
    function drawChart(events) {
      var box = document.getElementById('chart');
      if (!events || events.length === 0) {
        box.innerHTML = '<div class="hist-empty">本夜暂无记录，开启起夜监控后自动统计</div>';
        return;
      }
      // 按小时聚合，同时记住小时出现的先后顺序。
      // 关键：跨零点的那一夜（如 22、23、0、1 点）必须按时间先后排，
      // 不能像原来那样从 0 时排到 23 时，否则柱子顺序是乱的。
      var byHour = {}, order = [];
      var last = events[events.length - 1];
      for (var i = 0; i < events.length; i++) {
        var hh0 = events[i].h;
        if (!(hh0 in byHour)) { byHour[hh0] = 0; order.push(hh0); }
        byHour[hh0]++;
      }
      var max = 1;
      for (var m = 0; m < order.length; m++) if (byHour[order[m]] > max) max = byHour[order[m]];

      var hours = order;
      var W = 336, barW = 22, gap = 8, top = 22, base = 118, chartH = base - top;
      var totalW = hours.length * (barW + gap) + gap;
      if (totalW < W) totalW = W;
      var svg = '<svg width="' + totalW + '" height="' + (base + 20) + '" viewBox="0 0 ' + totalW + ' ' + (base + 20) + '">';
      // 基线
      svg += '<line x1="0" y1="' + base + '" x2="' + totalW + '" y2="' + base + '" stroke="rgba(255,255,255,.18)" stroke-width="1"/>';
      for (var j = 0; j < hours.length; j++) {
        var hour = hours[j];
        var v = byHour[hour];
        var bh = Math.max(4, (v / max) * chartH);
        var x = gap + j * (barW + gap);
        var y = base - bh;
        svg += '<rect x="' + x + '" y="' + y + '" width="' + barW + '" height="' + bh + '" rx="4" fill="#ffd76e" opacity="0.85"/>';
        svg += '<text class="chart-num" x="' + (x + barW/2) + '" y="' + (y - 4) + '" text-anchor="middle">' + v + '</text>';
        svg += '<text class="chart-xlabel" x="' + (x + barW/2) + '" y="' + (base + 14) + '" text-anchor="middle">' + hour + '时</text>';
      }
      svg += '</svg>';
      box.innerHTML = svg;

      document.getElementById('hTotal').textContent = events.length;
      var lm = ('0' + last.mo).slice(-2) + '/' + ('0' + last.d).slice(-2) + ' ' +
               ('0' + last.h).slice(-2) + ':' + ('0' + last.mi).slice(-2);
      document.getElementById('hLast').textContent = lm;
    }
    function loadHistory() {
      fetch('/history').then(function(r){ return r.json(); }).then(function(d){
        drawChart(d.events);
      }).catch(function(){});
    }
    function clearLog() {
      fetch('/clearlog').then(function(r){
        if (!r.ok) throw new Error('HTTP ' + r.status);
        return r.text();
      }).then(function(t){
        var ok = t.indexOf('OK') >= 0;
        toast(ok ? '起夜记录已清空' : '清空失败，请再点一次');
        if (ok) { loadHistory(); loadSleepStats(); }
      }).catch(function(e){ toast('清空失败(' + (e && e.message || '网络') + ')'); });
    }

    // ===== 睡眠分析：评分 + 体动分布（原生 SVG）=====
    function drawSleepChart(hours) {
      var box = document.getElementById('sleepChart');
      var has = false;
      for (var i = 0; i < hours.length; i++) if (hours[i] > 0) { has = true; break; }
      if (!has) {
        box.innerHTML = '<div class="hist-empty">暂无体动数据，睡一晚会自动记录</div>';
        return;
      }
      // 只画有体动的小时（聚焦真实活动时段）
      var list = [];
      var max = 1;
      for (var h = 0; h < 24; h++) {
        if (hours[h] > 0) list.push(h);
        if (hours[h] > max) max = hours[h];
      }
      var W = 336, barW = 22, gap = 8, top = 20, base = 104, chartH = base - top;
      var totalW = list.length * (barW + gap) + gap;
      if (totalW < W) totalW = W;
      var svg = '<svg width="' + totalW + '" height="' + (base + 20) + '" viewBox="0 0 ' + totalW + ' ' + (base + 20) + '">';
      svg += '<line x1="0" y1="' + base + '" x2="' + totalW + '" y2="' + base + '" stroke="rgba(255,255,255,.18)" stroke-width="1"/>';
      for (var j = 0; j < list.length; j++) {
        var hour = list[j], v = hours[hour];
        var bh = Math.max(4, (v / max) * chartH);
        var x = gap + j * (barW + gap), y = base - bh;
        svg += '<rect x="' + x + '" y="' + y + '" width="' + barW + '" height="' + bh + '" rx="4" fill="#4facfe" opacity="0.85"/>';
        svg += '<text class="chart-num" x="' + (x + barW/2) + '" y="' + (y - 4) + '" text-anchor="middle">' + v + '</text>';
        svg += '<text class="chart-xlabel" x="' + (x + barW/2) + '" y="' + (base + 14) + '" text-anchor="middle">' + hour + '时</text>';
      }
      svg += '</svg>';
      box.innerHTML = svg;
    }
    function gradeDesc(g) {
      if (g === '优秀') return '睡得踏实，体动和起夜都很少';
      if (g === '良好') return '整体不错，可再减少夜间干扰';
      if (g === '一般') return '体动或起夜偏多，注意睡眠环境';
      if (g === '较差') return '夜间活动频繁，建议调整作息';
      return '开启助眠/起夜监控后会自动记录体动';
    }
    function loadSleepStats() {
      fetch('/sleepstats').then(function(r){ return r.json(); }).then(function(d){
        var started = d.has || d.active;
        // 刚重置/刚开会话、还没有任何数据时不给满分，显示"记录中"
        var recording = started && d.motion === 0 && d.night === 0 && d.dur < 1;
        var showScore = started && !recording;
        document.getElementById('sScore').textContent = showScore ? d.score : '--';
        document.getElementById('sGrade').textContent = showScore ? d.grade : (recording ? '记录中' : '未开始');
        document.getElementById('sDesc').textContent = showScore ? gradeDesc(d.grade)
          : (recording ? '数据还太少，攒一会儿才出评分' : gradeDesc(''));
        document.getElementById('sBar').style.width = (showScore ? d.score : 0) + '%';
        document.getElementById('sMotion').textContent = d.motion;
        document.getElementById('sNight').textContent = d.night;
        document.getElementById('sDur').textContent = d.dur;
        drawSleepChart(d.hours);
      }).catch(function(){});
    }
    function clearSleep() {
      fetch('/clearsleep').then(function(r){
        if (!r.ok) throw new Error('HTTP ' + r.status);
        return r.text();
      }).then(function(t){
        var ok = t.indexOf('OK') >= 0;
        toast(ok ? '睡眠数据已重置' : '重置失败，请再点一次');
        if (ok) { loadSleepStats(); loadHistory(); }
      }).catch(function(e){ toast('重置失败(' + (e && e.message || '网络') + ')'); });
    }

    function saveSched() {
      var q = '/setsched?sh=' + (document.getElementById('sh').value || 22) +
              '&sm=' + (document.getElementById('sm').value || 0) +
              '&wh=' + (document.getElementById('wh').value || 7) +
              '&wm=' + (document.getElementById('wm').value || 0);
      fetch(q).then(function(r){ return r.text(); }).then(function(t){
        toast(t === 'OK' ? '定时已保存 ✓' : '保存失败');
        document.getElementById('sh').dataset.touched = '';
      }).catch(function(){ toast('保存失败'); });
    }
    ['sh','sm','wh','wm'].forEach(function(id){
      var el = document.getElementById(id);
      if (el) el.addEventListener('input', function(e){ e.target.dataset.touched = '1'; });
    });
    setInterval(refresh, 1500);
    // 起夜记录低频刷新：每 10 秒一次，够用且省流量
    setInterval(loadHistory, 10000);
    // 睡眠分析：每 10 秒刷新（体动统计变化较慢，不必太频繁）
    setInterval(loadSleepStats, 10000);
    refresh();
    loadHistory();
    loadSleepStats();
  </script>
</body>
</html>
)rawliteral";

// --- 日期/问候（供屏幕和网页共用）---
const char* weekNames[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};

void refreshTimeInfo() {
  if (!rtcOK) return;
  DateTime now = rtc.now();
  snprintf(dateStr, sizeof(dateStr), "%02d/%02d", now.month(), now.day());
  snprintf(weekStr, sizeof(weekStr), "%s", weekNames[now.dayOfTheWeek()]);
}

const char* getGreeting(int hour) {
  if (hour >= 5  && hour < 11) return "早上好，新的一天";
  if (hour >= 11 && hour < 13) return "中午好，记得休息";
  if (hour >= 13 && hour < 18) return "下午好，慢慢来";
  if (hour >= 18 && hour < 22) return "晚上好，放松一下";
  return "夜深了，早点休息";
}

const char* getGreetingShort(int hour) {
  if (hour >= 5  && hour < 11) return "GOOD MORNING";
  if (hour >= 11 && hour < 13) return "GOOD NOON";
  if (hour >= 13 && hour < 18) return "AFTERNOON";
  if (hour >= 18 && hour < 22) return "EVENING";
  return "GOOD NIGHT";
}

// ================= 简笔画绘制 =================
// 右侧绘图区：cx≈99, cy≈32，半径控制在 16 内，不越界（右边界 128）

// 小猫（睁眼，待机）
void drawCatOpen(int cx, int cy) {
  u8g2.drawCircle(cx, cy + 2, 14, U8G2_DRAW_ALL);
  // 两只耳朵（三角）
  u8g2.drawLine(cx - 13, cy - 6, cx - 11, cy - 16);
  u8g2.drawLine(cx - 11, cy - 16, cx - 3, cy - 11);
  u8g2.drawLine(cx + 13, cy - 6, cx + 11, cy - 16);
  u8g2.drawLine(cx + 11, cy - 16, cx + 3, cy - 11);
  // 眼睛（实心）
  u8g2.drawDisc(cx - 5, cy - 1, 2, U8G2_DRAW_ALL);
  u8g2.drawDisc(cx + 5, cy - 1, 2, U8G2_DRAW_ALL);
  // 鼻子
  u8g2.drawPixel(cx - 1, cy + 5);
  u8g2.drawPixel(cx, cy + 5);
  u8g2.drawPixel(cx + 1, cy + 5);
  u8g2.drawPixel(cx, cy + 6);
  // 嘴
  u8g2.drawLine(cx, cy + 6, cx - 3, cy + 9);
  u8g2.drawLine(cx, cy + 6, cx + 3, cy + 9);
  // 胡须
  u8g2.drawLine(cx - 9, cy + 5, cx - 17, cy + 3);
  u8g2.drawLine(cx - 9, cy + 8, cx - 17, cy + 9);
  u8g2.drawLine(cx + 9, cy + 5, cx + 17, cy + 3);
  u8g2.drawLine(cx + 9, cy + 8, cx + 17, cy + 9);
}

// 小猫（闭眼睡觉，打呼噜）
void drawCatSleep(int cx, int cy) {
  u8g2.drawCircle(cx, cy + 2, 14, U8G2_DRAW_ALL);
  u8g2.drawLine(cx - 13, cy - 6, cx - 11, cy - 16);
  u8g2.drawLine(cx - 11, cy - 16, cx - 3, cy - 11);
  u8g2.drawLine(cx + 13, cy - 6, cx + 11, cy - 16);
  u8g2.drawLine(cx + 11, cy - 16, cx + 3, cy - 11);
  // 闭眼（两段横线）
  u8g2.drawLine(cx - 8, cy, cx - 3, cy);
  u8g2.drawLine(cx + 3, cy, cx + 8, cy);
  // 鼻子
  u8g2.drawPixel(cx - 1, cy + 5);
  u8g2.drawPixel(cx, cy + 5);
  u8g2.drawPixel(cx + 1, cy + 5);
  u8g2.drawPixel(cx, cy + 6);
  // 小嘴
  u8g2.drawLine(cx, cy + 6, cx - 2, cy + 8);
  u8g2.drawLine(cx, cy + 6, cx + 2, cy + 8);
  // 胡须
  u8g2.drawLine(cx - 9, cy + 5, cx - 16, cy + 4);
  u8g2.drawLine(cx + 9, cy + 5, cx + 16, cy + 4);
  // Zzz（表示打呼噜）
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(cx + 12, cy - 12, "z");
  u8g2.drawStr(cx + 18, cy - 20, "Z");
}

// 小鸟（唤醒）
void drawBird(int bx, int by) {
  u8g2.drawCircle(bx, by, 10, U8G2_DRAW_ALL);          // 身体
  u8g2.drawCircle(bx + 9, by - 10, 7, U8G2_DRAW_ALL);  // 头
  // 喙
  u8g2.drawLine(bx + 15, by - 12, bx + 21, by - 10);
  u8g2.drawLine(bx + 15, by - 9,  bx + 21, by - 10);
  // 眼睛
  u8g2.drawDisc(bx + 11, by - 11, 1, U8G2_DRAW_ALL);
  // 尾巴（左侧扇形三根）
  u8g2.drawLine(bx - 10, by - 1, bx - 18, by - 6);
  u8g2.drawLine(bx - 10, by + 2, bx - 19, by + 1);
  u8g2.drawLine(bx - 10, by + 5, bx - 18, by + 8);
  // 脚（带爪）
  u8g2.drawLine(bx - 2, by + 10, bx - 2, by + 14);
  u8g2.drawLine(bx - 3, by + 14, bx + 1, by + 14);
  u8g2.drawLine(bx + 3, by + 10, bx + 3, by + 14);
  u8g2.drawLine(bx + 2, by + 14, bx + 6, by + 14);
}

// 月亮 + 星星（起夜）
void drawMoon(int cx, int cy) {
  // 月牙 = 实心大圆 减去 偏移的圆
  u8g2.drawDisc(cx, cy, 13, U8G2_DRAW_ALL);
  u8g2.setDrawColor(0);
  u8g2.drawDisc(cx + 7, cy - 4, 12, U8G2_DRAW_ALL);
  u8g2.setDrawColor(1);
  // 两颗星（十字）
  u8g2.drawPixel(cx + 12, cy - 14);
  u8g2.drawPixel(cx + 11, cy - 13);
  u8g2.drawPixel(cx + 12, cy - 13);
  u8g2.drawPixel(cx + 13, cy - 13);
  u8g2.drawPixel(cx + 12, cy - 12);
  u8g2.drawPixel(cx + 18, cy + 4);
  u8g2.drawPixel(cx + 17, cy + 5);
  u8g2.drawPixel(cx + 18, cy + 5);
  u8g2.drawPixel(cx + 19, cy + 5);
  u8g2.drawPixel(cx + 18, cy + 6);
}

// ================= 屏幕更新（成品级排版）=================
// mode 0=待机 1=助眠 2=唤醒 3=起夜
void updateDisplay(const char* modeName, int mode) {
  u8g2.clearBuffer();

  DateTime now = rtcOK ? rtc.now() : DateTime(2026, 1, 1, 0, 0, 0);
  char line[24];

  // ---- 左上：时间（大号）----
  u8g2.setFont(u8g2_font_fub20_tr);
  snprintf(line, sizeof(line), "%02d:%02d", now.hour(), now.minute());
  u8g2.drawStr(0, 22, line);

  // ---- 左中：光照 ----
  u8g2.setFont(u8g2_font_6x10_tr);
  int lightVal = analogRead(LDR_PIN);
  snprintf(line, sizeof(line), "LUX %d", lightVal);
  u8g2.drawStr(0, 34, line);

  // ---- 左下：日期 ----
  snprintf(line, sizeof(line), "%s %s", dateStr, weekStr);
  u8g2.drawStr(0, 45, line);

  // ---- 左底：模式名（带指示条）----
  u8g2.drawBox(0, 51, 3, 10);
  u8g2.setFont(u8g2_font_7x13B_tr);
  u8g2.drawStr(7, 61, modeName);

  // ---- 右侧：简笔画 ----
  if (mode == 1)      drawCatSleep(92, 34);
  else if (mode == 2) drawBird(95, 36);
  else if (mode == 3) drawMoon(94, 32);
  else                drawCatOpen(92, 34);

  // ---- 右下：连接设备点阵 ----
  int clients = WiFi.softAPgetStationNum();
  for (int i = 0; i < 3; i++)
    if (clients > i) u8g2.drawBox(112 + i * 5, 58, 3, 3);

  u8g2.sendBuffer();
}

// --- 模式动作 ---
// 进入睡眠状态（助眠/起夜）时确保会话已开启；已开启则不重置，避免切换丢数据
void ensureSleepSession() {
  if (!sleepSessionActive) startSleepSession();
}

void doSleep() {
  currentMode = MODE_SLEEP;
  isAutoNightMode = false;
  ensureSleepSession();          // 开始记录本夜体动
  sleepModeStartMs = millis();   // 开始计时：歌放完后自动转起夜监控
  sleepAutoSwitched = false;
  updateDisplay("SLEEP", 1);
  for (int i = 0; i < strip.numPixels(); i++) strip.setPixelColor(i, strip.Color(255, 50, 0)); // 暖黄光
  strip.show();
  myDFPlayer.volume(15);
  myDFPlayer.play(1);   // 0001.mp3《答案》
  lastMp3Cmd = "PLAY1";
}

void doWake() {
  currentMode = MODE_WAKE;
  isAutoNightMode = false;
  endSleepSession();             // 结束本夜会话，结算时长
  updateDisplay("WAKE", 2);
  for (int i = 0; i < strip.numPixels(); i++) strip.setPixelColor(i, strip.Color(255, 255, 255)); // 白光
  strip.show();
  myDFPlayer.volume(20);
  myDFPlayer.play(2);   // 0002.mp3《Love Story》（SD 卡文件名保持 0002.mp3）
  lastMp3Cmd = "PLAY2";
}

void doNight() {
  currentMode = MODE_NIGHT;
  isAutoNightMode = true;
  nightCooling = false;          // 刚进入守夜，清掉上一轮的冷却
  ensureSleepSession();          // 起夜监控也是在睡，接着记体动
  updateDisplay("NIGHT", 3);
  strip.clear();
  strip.show();
  myDFPlayer.stop();
  lastMp3Cmd = "STOP";
}

void doOff() {
  currentMode = MODE_IDLE;
  isAutoNightMode = false;
  endSleepSession();             // 关闭也要结束会话，避免时长一直涨
  updateDisplay("STANDBY", 0);
  strip.clear();
  strip.show();
  myDFPlayer.stop();
  lastMp3Cmd = "STOP";
}

// --- 灯带节奏动画：全部由 millis 计算，非阻塞 ---
// 每 LED_FRAME_MS 刷新一次；不占主循环，网页照常秒回
void updateLedAnimation() {
  if (millis() - lastLedFrame < LED_FRAME_MS) return;
  lastLedFrame = millis();

  unsigned long t = millis();
  int n = strip.numPixels();

  // 起夜触发优先：柔白呼吸，1.8s 周期
  if (nightLightOn) {
    float wave = (sin(2.0 * PI * t / 1800.0) + 1.0) / 2.0;
    uint8_t b = 70 + (uint8_t)(wave * 130);           // 70..200
    for (int i = 0; i < n; i++)
      strip.setPixelColor(i, strip.Color(b, b, (uint8_t)(b * 0.85)));
    strip.show();
    return;
  }

  switch (currentMode) {
    case MODE_SLEEP: {
      // 助眠：暖橙慢呼吸，4s 周期，像烛火
      float wave = (sin(2.0 * PI * t / 4000.0 - PI / 2) + 1.0) / 2.0;
      uint8_t b = 15 + (uint8_t)(wave * 185);          // 15..200
      for (int i = 0; i < n; i++)
        strip.setPixelColor(i, strip.Color(b, (uint8_t)(b * 0.30), (uint8_t)(b * 0.05)));
      strip.show();
      break;
    }
    case MODE_WAKE: {
      // 唤醒：暖白流光追逐，亮点沿灯带跑，周期约 1s
      int head = (t / 85) % n;
      for (int i = 0; i < n; i++) {
        int d = (i - head + n) % n;                    // 顺向距离
        uint8_t b = (d == 0) ? 255 : (d == 1) ? 120 : (d == 2) ? 50 : 18;
        strip.setPixelColor(i, strip.Color(b, (uint8_t)(b * 0.92), (uint8_t)(b * 0.75)));
      }
      strip.show();
      break;
    }
    case MODE_IDLE:
    case MODE_NIGHT:
    default:
      // 待机 / 起夜待命：熄灭
      strip.clear();
      strip.show();
      break;
  }
}

// --- 开机呼吸指示：仅 setup 阶段调用（网络未启动，短 delay 可接受）---
// 平滑的 0→亮→0 呼吸，代替原先的"红闪/绿闪"
void bootBreath(uint8_t r, uint8_t g, uint8_t b, int cycles, int periodMs) {
  int n = strip.numPixels();
  const int steps = 28;
  for (int c = 0; c < cycles; c++) {
    for (int s = 0; s < steps; s++) {
      float k = sin((float)s / steps * PI);          // 0→1→0 正弦呼吸
      uint8_t rr = (uint8_t)(r * k), gg = (uint8_t)(g * k), bb = (uint8_t)(b * k);
      for (int i = 0; i < n; i++) strip.setPixelColor(i, strip.Color(rr, gg, bb));
      strip.show();
      delay(periodMs / steps);
    }
  }
  strip.clear();
  strip.show();
}

// --- 请求模式切换：只置标志，慢动作交给 loop ---
void requestMode(int m) { pendingMode = m; }

// --- 定时自动切换：到点进对应模式，每天只触发一次 ---
void checkSchedule() {
  if (!rtcOK) return;
  DateTime now = rtc.now();
  int dayKey = now.year() * 10000 + now.month() * 100 + now.day();

  if (now.hour() == autoSleepH && now.minute() == autoSleepM) {
    if (lastAutoSleepDay != dayKey) {
      lastAutoSleepDay = dayKey;
      requestMode(0);   // 自动助眠
    }
  }
  if (now.hour() == autoWakeH && now.minute() == autoWakeM) {
    if (lastAutoWakeDay != dayKey) {
      lastAutoWakeDay = dayKey;
      requestMode(1);   // 自动唤醒
    }
  }
}

// ================= 起夜事件记录（NVS 持久化）=================
// 上电从 NVS 读回历史记录
void loadNightLog() {
  prefs.begin("restlight", false);
  nightLogCount = prefs.getInt("nCount", 0);
  if (nightLogCount > MAX_NIGHT_EVENTS) nightLogCount = MAX_NIGHT_EVENTS;
  nightLogHead = nightLogCount % MAX_NIGHT_EVENTS;
  if (nightLogCount > 0) {
    prefs.getBytes("nLog", nightLog, nightLogCount * sizeof(NightEvent));
  }
}

// 落盘到 NVS
void saveNightLog() {
  prefs.putInt("nCount", nightLogCount);
  if (nightLogCount > 0) {
    prefs.putBytes("nLog", nightLog, nightLogCount * sizeof(NightEvent));
  }
}

// 记录一次起夜事件（环形缓冲，30 秒去抖）
void recordNightEvent() {
  unsigned long nowMs = millis();
  if (nowMs - lastNightRecMs < NIGHT_REC_GAP_MS) return;  // 去抖，防一次起夜被记多笔
  lastNightRecMs = nowMs;

  DateTime now = rtcOK ? rtc.now() : DateTime(2026, 1, 1, 0, 0, 0);
  nightLog[nightLogHead] = {(uint16_t)now.year(), now.month(), now.day(), now.hour(), now.minute()};
  nightLogHead = (nightLogHead + 1) % MAX_NIGHT_EVENTS;
  if (nightLogCount < MAX_NIGHT_EVENTS) nightLogCount++;
  saveNightLog();

  // 同时计入本次睡眠会话的起夜数（睡眠评分用）
  if (sleepSessionActive) {
    sessionNightEvents++;
    motionDirty = true;
  }
}

// ================= 睡眠体动 & 评分 =================
// 上电从 NVS 读回体动统计
void loadMotionData() {
  motionTotal = prefs.getUInt("mTotal", 0);
  sessionNightEvents = prefs.getInt("mNight", 0);
  sessionDurationMin = prefs.getUInt("mDur", 0);
  sessionHasData = prefs.getBool("mHas", false);
  if (prefs.getBytes("mHour", motionByHour, sizeof(motionByHour)) != sizeof(motionByHour)) {
    memset(motionByHour, 0, sizeof(motionByHour));
  }
}

// 落盘体动统计（脏标记控制，避免频繁擦写 flash）
void saveMotionData() {
  prefs.putUInt("mTotal", motionTotal);
  prefs.putInt("mNight", sessionNightEvents);
  prefs.putUInt("mDur", sessionDurationMin);
  prefs.putBool("mHas", sessionHasData);
  prefs.putBytes("mHour", motionByHour, sizeof(motionByHour));
  motionDirty = false;
}

// 开始一次睡眠会话：清空上一轮统计
void startSleepSession() {
  sleepSessionActive = true;
  sessionHasData = true;
  sessionStartMs = millis();
  sessionDurationMin = 0;
  motionTotal = 0;
  sessionNightEvents = 0;
  memset(motionByHour, 0, sizeof(motionByHour));
  lastPirState = digitalRead(PIR_PIN) == HIGH;
  motionDirty = true;
  saveMotionData();
  if (rtcOK) {
    DateTime now = rtc.now();
    sessionStartH = now.hour();
    sessionStartMi = now.minute();
  }
}

// 结束睡眠会话：结算时长
void endSleepSession() {
  if (!sleepSessionActive) return;
  sleepSessionActive = false;
  sessionDurationMin = (millis() - sessionStartMs) / 60000UL;
  motionDirty = true;
  saveMotionData();
}

// 每轮 loop 调用：PIR 上升沿 = 一次体动，按小时分桶
void pollMotion() {
  bool pir = digitalRead(PIR_PIN) == HIGH;
  bool rising = pir && !lastPirState;   // LOW→HIGH 才算一次，持续 HIGH 不重复计
  lastPirState = pir;

  if (!sleepSessionActive || !rising) {
    // 即使不计，也要定时落盘
    if (motionDirty && millis() - lastMotionSaveMs > MOTION_SAVE_GAP_MS) {
      lastMotionSaveMs = millis();
      saveMotionData();
    }
    return;
  }

  unsigned long nowMs = millis();
  if (nowMs - lastMotionMs < MOTION_GAP_MS) return;  // 2s 去抖，防一次翻身抖动记多笔
  lastMotionMs = nowMs;

  if (rtcOK) {
    int h = rtc.now().hour();
    if (h >= 0 && h < MOTION_HOURS && motionByHour[h] < 65535) motionByHour[h]++;
  }
  motionTotal++;
  motionDirty = true;
}

// 睡眠评分（0-100）：体动越少、起夜越少、时长越接近 7-8h 分越高
// 公式可讲清楚：基础分 100，体动扣分 + 起夜扣分 + 时长扣分
int computeSleepScore() {
  if (!sessionHasData) return 0;

  int score = 100;

  // 1) 体动扣分：每 10 次体动扣 3 分，最多扣 40 分
  int motionPenalty = (motionTotal / 10) * 3;
  if (motionPenalty > 40) motionPenalty = 40;
  score -= motionPenalty;

  // 2) 起夜扣分：每次起夜扣 5 分，最多扣 25 分
  int nightPenalty = sessionNightEvents * 5;
  if (nightPenalty > 25) nightPenalty = 25;
  score -= nightPenalty;

  // 3) 时长扣分：理想 420~480 分钟（7~8h），偏差越大扣越多，最多扣 35 分
  //    会话进行中不扣时长分（还没睡完，按"没睡够"扣分不合理）；
  //    只有会话结束（醒来/关闭）后才按时长结算
  if (!sleepSessionActive) {
    uint32_t dur = sessionDurationMin;
    if (dur > 0) {
      int diff;
      if (dur < 420)      diff = 420 - (int)dur;
      else if (dur > 480) diff = (int)dur - 480;
      else                diff = 0;
      int durPenalty = (diff / 30) * 5;      // 每偏差 30 分钟扣 5 分
      if (durPenalty > 35) durPenalty = 35;
      score -= durPenalty;
    }
  }

  if (score < 0) score = 0;
  if (score > 100) score = 100;
  return score;
}

const char* scoreGrade(int s) {
  if (s >= 85) return "优秀";
  if (s >= 70) return "良好";
  if (s >= 55) return "一般";
  return "较差";
}

// 睡眠分析接口：评分 + 等级 + 体动分布
void handleSleepStats() {
  int score = computeSleepScore();
  uint32_t dur = sleepSessionActive ? ((millis() - sessionStartMs) / 60000UL) : sessionDurationMin;
  String json = "{";
  json += "\"score\":" + String(score) + ",";
  json += "\"grade\":\"" + String(scoreGrade(score)) + "\",";
  json += "\"motion\":" + String(motionTotal) + ",";
  json += "\"night\":" + String(sessionNightEvents) + ",";
  json += "\"dur\":" + String(dur) + ",";
  json += "\"active\":" + String(sleepSessionActive ? 1 : 0) + ",";
  json += "\"has\":" + String(sessionHasData ? 1 : 0) + ",";
  json += "\"hours\":[";
  for (int h = 0; h < MOTION_HOURS; h++) {
    if (h) json += ",";
    json += String(motionByHour[h]);
  }
  json += "]}";
  server.send(200, "application/json", json);
}

// 清空睡眠数据（起夜记录一并清，避免"重置后起夜柱状图还在"的错觉）
void handleClearSleep() {
  motionTotal = 0;
  sessionNightEvents = 0;
  sessionDurationMin = 0;
  sessionHasData = false;
  memset(motionByHour, 0, sizeof(motionByHour));

  nightLogCount = 0;
  nightLogHead = 0;
  saveNightLog();

  // 关键：正在助眠/起夜模式下重置，必须重新开一轮会话，
  // 否则 sleepSessionActive 停在 false，之后体动再也不计数，用户会误以为重置坏了
  if (currentMode == MODE_SLEEP || currentMode == MODE_NIGHT) {
    startSleepSession();
  } else {
    sleepSessionActive = false;
    motionDirty = true;
    saveMotionData();
  }
  server.send(200, "text/plain", "OK");
}

// --- 路由处理 ---
void handleRoot() { server.send(200, "text/html", index_html); }
void handleSleep() { requestMode(0); server.send(200, "text/plain", "OK"); }
void handleWake()  { requestMode(1); server.send(200, "text/plain", "OK"); }
void handleNight() { requestMode(2); server.send(200, "text/plain", "OK"); }
void handleOff()   { requestMode(3); server.send(200, "text/plain", "OK"); }

// 一键校时：网页把手机当前时间传进来，写进 DS3231
void handleSetTime() {
  if (!rtcOK) { server.send(503, "text/plain", "NORTCLOCK"); return; }
  int y  = server.arg("y").toInt();
  int mo = server.arg("mo").toInt();
  int d  = server.arg("d").toInt();
  int h  = server.arg("h").toInt();
  int mi = server.arg("mi").toInt();
  int s  = server.arg("s").toInt();
  if (y < 2024 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) {
    server.send(400, "text/plain", "BADTIME");
    return;
  }
  rtc.adjust(DateTime(y, mo, d, h, mi, s));
  rtcOK = true;
  refreshTimeInfo();
  updateDisplay(currentMode == MODE_IDLE ? "STANDBY" : "SLEEP",
                (int)currentMode);
  server.send(200, "text/plain", "OK");
}

// 网页改定时时间（不用重烧固件）
void handleSetSched() {
  int sh = server.arg("sh").toInt();
  int sm = server.arg("sm").toInt();
  int wh = server.arg("wh").toInt();
  int wm = server.arg("wm").toInt();
  if (sh < 0 || sh > 23 || wh < 0 || wh > 23 || sm < 0 || sm > 59 || wm < 0 || wm > 59) {
    server.send(400, "text/plain", "BADTIME");
    return;
  }
  autoSleepH = sh; autoSleepM = sm;
  autoWakeH = wh;  autoWakeM = wm;
  lastAutoSleepDay = -1;  // 重置，让新设置当天即可生效
  lastAutoWakeDay = -1;
  server.send(200, "text/plain", "OK");
}

// 起夜历史接口：网页画柱状图用，按时间正序返回
// 返回 {"count":N,"events":[{"y":..,"mo":..,"d":..,"h":..,"mi":..}, ...]}
// 起夜记录：只返回"本夜"，即最近 12 小时内的记录（跨零点自动衔接）。
// 原先把所有历史记录按小时简单相加，昨晚 2 点和今晚 2 点会并成同一根柱子，
// 而旁边的睡眠评分是单次会话口径，两张卡片说的不是一回事，答辩讲不清。
void handleHistory() {
  const uint32_t NIGHT_WINDOW_S = 12UL * 3600UL;
  DateTime now = rtcOK ? rtc.now() : DateTime(2026, 1, 1, 0, 0, 0);
  uint32_t nowTs = now.unixtime();
  bool filterOn = rtcOK && nowTs > 1700000000UL;   // 时钟校准过才按时间过滤，否则不过滤

  int kept = 0;
  String body = "";
  for (int i = 0; i < nightLogCount; i++) {
    int idx = (nightLogHead - nightLogCount + i + MAX_NIGHT_EVENTS) % MAX_NIGHT_EVENTS;
    NightEvent e = nightLog[idx];
    DateTime et(e.y, e.mo, e.d, e.h, e.mi, 0);
    uint32_t ets = et.unixtime();
    // 太旧的（超过 12 小时）不算本夜；时间戳在未来的（校时前的旧记录）保留
    if (filterOn && nowTs > ets && nowTs - ets > NIGHT_WINDOW_S) continue;
    if (kept) body += ",";
    body += "{\"y\":" + String(e.y) + ",\"mo\":" + String(e.mo) +
            ",\"d\":" + String(e.d) + ",\"h\":" + String(e.h) +
            ",\"mi\":" + String(e.mi) + "}";
    kept++;
  }
  String json = "{\"count\":" + String(kept) + ",\"total\":" + String(nightLogCount) +
                ",\"scope\":" + String(filterOn ? (int)(NIGHT_WINDOW_S / 3600) : 0) +
                ",\"events\":[" + body + "]}";
  server.send(200, "application/json", json);
}

// 清空起夜记录
void handleClearLog() {
  nightLogCount = 0;
  nightLogHead = 0;
  saveNightLog();
  // 评分里的起夜数同步归零，否则两张卡片数字打架，看着像没清掉
  sessionNightEvents = 0;
  motionDirty = true;
  server.send(200, "text/plain", "OK");
}

// 状态接口：网页轮询拿实时状态
void handleStatus() {
  if (rtcOK) refreshTimeInfo();
  char timeStr[16];
  if (rtcOK) {
    DateTime now = rtc.now();
    snprintf(timeStr, sizeof(timeStr), "%02d:%02d", now.hour(), now.minute());
  } else {
    snprintf(timeStr, sizeof(timeStr), "--:--");
  }
  String json = "{";
  json += "\"mode\":" + String((int)currentMode) + ",";
  json += "\"clients\":" + String(WiFi.softAPgetStationNum()) + ",";
  json += "\"cmd\":\"" + String(lastMp3Cmd) + "\",";
  json += "\"time\":\"" + String(timeStr) + "\",";
  json += "\"date\":\"" + String(dateStr) + " " + String(weekStr) + "\",";
  json += "\"greet\":\"" + String(rtcOK ? getGreeting(rtc.now().hour()) : "时间未同步") + "\",";
  json += "\"lux\":" + String(analogRead(LDR_PIN)) + ",";
  json += "\"sh\":" + String(autoSleepH) + ",\"sm\":" + String(autoSleepM) + ",";
  json += "\"wh\":" + String(autoWakeH) + ",\"wm\":" + String(autoWakeM);
  json += "}";
  server.send(200, "application/json", json);
}

void setup() {
  // ===== 上电：绿色呼吸一次，表示正在启动（取代红闪自检）=====
  strip.begin();
  // 灯带取电保护：12 颗 WS2812B 全白满载约 720mA，而板上 +5V 走线仅 20mil，
  // 且与 ESP32/OLED 共网。限制到 128/255(~50%) 把峰值电流压到 ~360mA，
  // 避免细走线发热、5V 被拉低导致 ESP32 复位。床头助眠灯 50% 亮度已足够。
  strip.setBrightness(128);
  strip.show();
  bootBreath(0, 255, 80, 1, 1400);   // 柔绿呼吸 1 次，约 1.4s

  pinMode(PIR_PIN, INPUT);

  // --- WiFi 热点（AP模式）---
  WiFi.mode(WIFI_AP);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);
  // 读回起夜历史（NVS）
  loadNightLog();
  loadMotionData();   // 读回体动统计

  apOK = WiFi.softAP(ssid, password);
  // 热点就绪：绿色呼吸确认；失败：红色慢呼吸报警（不再闪烁）
  if (apOK) bootBreath(0, 255, 120, 2, 1200);   // 柔绿呼吸 2 次
  else      bootBreath(255, 40, 20, 3, 1000);   // 红色慢呼吸 3 次

  // SSD1315 OLED 初始化：硬件I2C
  Wire.begin(I2C_SDA, I2C_SCL);
  u8g2.begin();
  u8g2.setPowerSave(0);
  u8g2.clearBuffer();
  u8g2.sendBuffer();

  if (!rtc.begin()) {
    rtcOK = false;
  } else {
    refreshTimeInfo();
    // 时间明显不合理（年份<2026）则用编译时间校时一次
    if (rtc.now().year() < 2026) {
      rtc.adjust(DateTime(F(__DATE__), F(__TIME__)));
      refreshTimeInfo();
    }
  }

  server.on("/", handleRoot);
  server.on("/sleep", handleSleep);
  server.on("/wake", handleWake);
  server.on("/night", handleNight);
  server.on("/off", handleOff);
  server.on("/status", handleStatus);
  server.on("/settime", handleSetTime);
  server.on("/setsched", handleSetSched);
  server.on("/history", handleHistory);
  server.on("/clearlog", handleClearLog);
  server.on("/sleepstats", handleSleepStats);
  server.on("/clearsleep", handleClearSleep);
  server.begin();

  // 先把屏幕刷出来，不让 DFPlayer 初始化拖住显示
  updateDisplay("STANDBY", 0);

  // === DFPlayer 走 UART1 干净脚(GPIO3/10) ===
  // 兼容版 DFPlayer 不回 ACK：无 ACK 初始化，命令"发完就跑"
  mp3Serial.begin(9600, SERIAL_8N1, MP3_UART_RX, MP3_UART_TX);
  myDFPlayer.begin(mp3Serial, false, false);
  myDFPlayer.volume(20);
  lastMp3Cmd = "READY";
  myDFPlayer.stop();
}

void loop() {
  server.handleClient();

  // 体动采集：每轮采样 PIR 上升沿（助眠/起夜会话期间才计数）
  pollMotion();

  // 执行模式切换
  if (pendingMode >= 0) {
    int m = pendingMode;
    pendingMode = -1;
    if (m == 0) doSleep();
    else if (m == 1) doWake();
    else if (m == 2) doNight();
    else if (m == 3) doOff();
  }

  // 助眠模式：歌放完（约 5 分钟）后自动转入起夜监控。
  // 原来助眠时 isAutoNightMode=false，整夜起夜都不记录、灯也不亮，这是个大坑。
  if (currentMode == MODE_SLEEP && !sleepAutoSwitched &&
      millis() - sleepModeStartMs >= SLEEP_TO_NIGHT_MS) {
    sleepAutoSwitched = true;
    requestMode(2);              // 2 = 起夜模式，交给下一轮 loop 执行，不乱状态
  }

  // 自动起夜逻辑：非阻塞状态机，亮5秒
  if (isAutoNightMode) {
    // 冷却计时：到点解除，之后才允许重新触发
    if (nightCooling && millis() - nightCoolStart >= NIGHT_COOLDOWN_MS) {
      nightCooling = false;
    }

    if (!nightLightOn) {
      int lightVal = analogRead(LDR_PIN);
      // 演示模式（LDR_DEMO_BYPASS=1）：光敏还没焊，忽略光照只靠 PIR 触发，
      // 否则浮空读数乱跳会让演示变成抽奖。焊好光敏后把宏改成 0 恢复双条件判断。
      bool isDark = LDR_DEMO_BYPASS ? true : (lightVal < LUX_NIGHT_TH);
      if (!nightCooling && isDark && digitalRead(PIR_PIN) == HIGH) {
        nightLightOn = true;
        nightLightStart = millis();
        recordNightEvent();   // 记录本次起夜（带时间戳，写入 NVS）
        updateDisplay("GET UP", 3);
        for (int i = 0; i < strip.numPixels(); i++)
          strip.setPixelColor(i, strip.Color(100, 100, 100));
        strip.show();
      }
    } else if (millis() - nightLightStart >= NIGHT_LIGHT_MS) {
      nightLightOn = false;
      nightCoolStart = millis();   // 熄灭即开始冷却，防止人没走灯又亮
      nightCooling = true;
      strip.clear();
      strip.show();
      updateDisplay("NIGHT", 3);
    }
  }

  // 定时自动切换：每 15 秒查一次
  static unsigned long lastSchedCheck = 0;
  if (millis() - lastSchedCheck > SCHEDULE_CHECK_MS) {
    lastSchedCheck = millis();
    checkSchedule();
  }

  // 每秒刷新一次屏幕（时间走动 + 日期星期）
  static unsigned long lastUpdate = 0;
  if (millis() - lastUpdate > 1000) {
    lastUpdate = millis();
    refreshTimeInfo();
    if (!nightLightOn) {
      if (currentMode == MODE_IDLE) updateDisplay("STANDBY", 0);
      else if (currentMode == MODE_SLEEP) updateDisplay("SLEEP", 1);
      else if (currentMode == MODE_WAKE) updateDisplay("WAKE", 2);
      else if (currentMode == MODE_NIGHT) updateDisplay("NIGHT", 3);
    }
  }

  // 灯带节奏动画：非阻塞刷新，网页响应不受影响
  updateLedAnimation();
}
