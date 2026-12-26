/* *****************************************************************
 * 手指开关 v3 —— ESP8266(ESP-01S) + SG90 舵机 + 点灯科技(Blinker)
 *
 * 相对 v2 的改动：
 *  1. WiFi 不再写死在代码里：首次上电进入配网，凭证存 EEPROM，之后上电直连
 *  2. 点灯 App 面板加“重新配网”按钮：在线时点一下擦除凭证、重启回配网
 *  3. 掉线策略：WiFi 断开后无限期自动重连，【不自动擦凭证、不自动回配网】
 *     —— 关机很久、路由器很久没开都属正常，凭证没失效；路由器恢复后自动连上。
 *     只有 App 按钮（在线时）或实体/串口擦除才会主动重配网。
 *  4. 语音平台：保留米家(小爱)；天猫精灵、小度已精简不编入；能否绑定同步看云端桥接。
 *  5. 保留：非阻塞按压状态机、角度/保持时间可配、动作互斥、角度限位、
 *     上电先钉住信号脚防舵机自转、WiFi 自动重连、状态回显
 *  6. 对外上报三个数据键：switch(开关 on/off)、angle(舵机角度 0~180)、
 *     mode(动作 idle/pressing/holding)，供 App 自动化、触发器、语音判断使用
 *
 * 接线（按视频作者接法，ESP-01S）：舵机红→VCC 供电轨，灰/棕→GND 公共地，橙→IO2(脚2)；
 * 所有 GND 拧在一起（共地）；CH_PD(脚7) 接 VCC 使能，其余 RXD/TXD/IO0/RST 悬空。
 * 电解电容并联在供电轨正线与地线之间：正极(长脚/无白条)接正轨，负极(短脚/−白条)接地轨，
 * 不要串在线上；极性接反会鼓包漏液。
 * 注意：ESP-01S 的 VCC 只能进 3.3V；若 USB 模块只引出 5V，必须经带 3.3V 输出的
 * 转接板/稳压后再接 VCC。严禁把舵机红、USB 5V 接到模组 VCC 脚（5V 会直接烧芯片）。
 * 接线图见仓库 wiring/ 目录。
 * *****************************************************************/

#define BLINKER_WIFI

// 配网方式二选一：EspTouch(广播) 或 ApConfig(设备开热点)。当前用 ApConfig 热点配网
// #define BLINKER_ESP_SMARTCONFIG
#define BLINKER_APCONFIG

// ===== 语音平台：保留米家(小爱)；天猫精灵、小度已精简移除，需要哪家再取消注释 =====
// #define BLINKER_ALIGENIE_LIGHT   // 天猫精灵（已精简移除）
#define BLINKER_MIOT_LIGHT       // 小爱 / 米家
// #define BLINKER_DUEROS_LIGHT     // 小度（已精简移除）

#include <Blinker.h>

#ifdef ESP32
#include <ESP32Servo.h>
#else
#include <Servo.h>
#endif

// ======================== 连接参数 ========================
// 只填点灯 App 里生成的 12 位设备密钥；WiFi 走配网，不再写死
char auth[] = "YOUR_12_DIGIT_BLINKER_KEY";

// ======================== 舵机动作参数（按实物标定，最常改这里） ========================
#define SERVO_PIN        2     // GPIO2 = NodeMCU 上的 D4（strapping 脚，条件允许可换 D1/D2/D5）
#define IDLE_ANGLE       0     // 空闲位：手指离开按键的角度（若是 360° 连续旋转舵机，停止位应填 90）
#define PRESS_ANGLE     90     // 按压位：手指顶到按键的角度
#define REVERSE_ANGLE  180     // 反向按压位（手指反装时用）
#define PRESS_HOLD_MS   350    // 按住按键保持时间（电脑电源键建议 400~500ms）
#define SETTLE_MS       120    // 每段动作之间留的机械稳定时间
#define ANGLE_MIN        0
#define ANGLE_MAX      180
#define SERVO_MIN_PULSE  544   // 舵机 0° 脉宽(µs)，SG90 典型 544
#define SERVO_MAX_PULSE 2400   // 舵机 180° 脉宽(µs)，SG90 典型 2400

// ======================== App 组件键名（与点灯面板保持一致） ========================
BlinkerButton BtnReset("btn-reset");
BlinkerButton Btn90("btn-90");
BlinkerButton Btn180("btn-180");
BlinkerSlider SliderAngle("ran-angle");
BlinkerButton BtnPress("btn-press");
BlinkerButton BtnReverse("btn-reverse-press");
BlinkerButton BtnForward("btn-forward");
BlinkerButton BtnBackward("btn-backward");
BlinkerButton BtnStop("btn-stop");
BlinkerButton BtnReconfig("btn-reconfig");   // 面板上的“重新配网”按钮
BlinkerText   TextStatus("tex-status");

Servo myServo;

// ---------- 按压动作状态机（非阻塞） ----------
enum ActState { ACT_IDLE, ACT_GO_PRESS, ACT_HOLD, ACT_GO_RETURN };
ActState actState = ACT_IDLE;
ActState lastReportedState = ACT_IDLE;   // 已上报给 App 的动作状态，避免重复发消息
uint32_t actTimer = 0;
bool actionBusy   = false;

int  currentAngle = IDLE_ANGLE;
bool deviceOn     = false;   // 上报给语音平台的开关状态（回声用）

// ======================== 内部工具 ========================
int clampAngle(int a) { return constrain(a, ANGLE_MIN, ANGLE_MAX); }

void showStatus(const String & msg) {
  TextStatus.print(msg);
  BLINKER_LOG(msg);
}

// ---------- 对外状态上报（供 App 自动化 / 触发器 / 语音判断） ----------
// 内置开关保留字键名就是 "switch"；angle / mode 为自定义数据键
void publishSwitch() { BUILTIN_SWITCH.print(deviceOn ? "on" : "off"); }
void publishAngle()  { Blinker.print("angle", currentAngle); }

const char* modeName(ActState s) {
  switch (s) {
    case ACT_GO_PRESS:
    case ACT_GO_RETURN: return "pressing";
    case ACT_HOLD:      return "holding";
    default:            return "idle";
  }
}
void publishMode() { Blinker.print("mode", String(modeName(actState))); }
void publishAllStates() { publishSwitch(); publishAngle(); publishMode(); }

void setAngle(int angle) {
  angle = clampAngle(angle);
  myServo.write(angle);
  currentAngle = angle;
  publishAngle();
}

// 启动一次按压（非阻塞，动作期间不卡 Blinker.run()）
// 返回 true 表示动作已启动；false 表示动作进行中、本次被忽略
bool startPress(bool reverse) {
  if (actionBusy) { showStatus("动作进行中，忽略本次指令"); return false; }
  actionBusy   = true;
  actState    = ACT_GO_PRESS;
  actTimer    = millis();
  setAngle(reverse ? REVERSE_ANGLE : PRESS_ANGLE);
  showStatus(reverse ? "执行反向按压..." : "执行按压...");
  return true;
}

// 在 loop 里推进状态机
void updateAction() {
  uint32_t now = millis();
  switch (actState) {
    case ACT_GO_PRESS:
      if (now - actTimer >= SETTLE_MS) { actState = ACT_HOLD; actTimer = now; }
      break;
    case ACT_HOLD:
      if (now - actTimer >= PRESS_HOLD_MS) {
        actState = ACT_GO_RETURN;
        actTimer = now;
        setAngle(IDLE_ANGLE);
      }
      break;
    case ACT_GO_RETURN:
      if (now - actTimer >= SETTLE_MS) {
        actState    = ACT_IDLE;
        actionBusy  = false;
        currentAngle = IDLE_ANGLE;
        publishAngle();
        showStatus("按压完成，已复位");
      }
      break;
    default:
      break;
  }

  // 动作状态发生变化时才上报，避免重复发消息
  if (actState != lastReportedState) {
    lastReportedState = actState;
    publishMode();
  }
}

// ======================== App 按钮 / 滑块回调 ========================
void cbReset(const String &)  { setAngle(IDLE_ANGLE);  showStatus("回到空闲位 " + String(currentAngle) + "°"); }
void cb90(const String &)    { setAngle(90);          showStatus("角度：" + String(currentAngle) + "°"); }
void cb180(const String &)   { setAngle(180);         showStatus("角度：" + String(currentAngle) + "°"); }
void cbSlider(int32_t v)     { setAngle((int)v);      showStatus("滑块角度：" + String(currentAngle) + "°"); }

void cbPress(const String & s) {
  if (s == "on" || s == "toggle") {
    if (!startPress(false)) return;   // 动作进行中：不翻转回声状态，避免与实际动作不一致
    deviceOn = !deviceOn;   // 点动切换：内部记录状态翻转（物理状态无反馈，仅供回声/触发器用）
    publishSwitch();
  }
}
void cbReverse(const String & s) {
  if (s == "on" || s == "toggle") {
    if (!startPress(true)) return;
    deviceOn = !deviceOn;
    publishSwitch();
  }
}

// 正/反转与停止：180° 舵机当作位置限位用；若为 360° 连续旋转舵机，需另调速脉宽
void cbForward(const String & s)  { if (s == "on") setAngle(PRESS_ANGLE);  else setAngle(IDLE_ANGLE); }
void cbBackward(const String & s) { if (s == "on") setAngle(REVERSE_ANGLE); else setAngle(IDLE_ANGLE); }
void cbStop(const String &)       { setAngle(IDLE_ANGLE); }

// App 内“重新配网”：在线时擦除凭证，重启后进入配网模式
// 注：Blinker.reset() 内部已擦除凭证并重启；掉线时 App 按钮点不到，只能靠实体/串口擦除
void cbReconfig(const String &) {
  showStatus("已擦除配网信息，重启后进入配网");
  Blinker.reset();
}

// ======================== 语音平台统一处理 ========================
// 墙开关是“点动切换”：无论开灯还是关灯都按一下。
// 若你的结构是推拉到位式（ON 顶住 / OFF 松开），可改成只在 on 时按压。
void handleVoicePower(const String & state) {
  bool targetOn = (state == BLINKER_CMD_ON);
  if (!startPress(false)) { showStatus("动作进行中，忽略语音指令"); return; }
  deviceOn = targetOn;
  publishSwitch();
  showStatus(targetOn ? "语音：开灯" : "语音：关灯");
}

// ---------- 小爱 / 米家 ----------
#ifdef BLINKER_MIOT_LIGHT
void miotPowerState(const String & state) {
  handleVoicePower(state);
  BlinkerMIOT.powerState(deviceOn ? "on" : "off");
  BlinkerMIOT.print();
}
void miotQuery(int32_t) {
  BlinkerMIOT.powerState(deviceOn ? "on" : "off");
  BlinkerMIOT.print();
}
#endif

// 设备上线心跳：回显当前角度，并重发 switch / angle / mode 供 App 同步
void heartbeat() {
  TextStatus.print("在线，当前角度：" + String(currentAngle) + "°");
  publishAllStates();
}

// ======================== 初始化 ========================
void setup() {
  Serial.begin(115200);
  BLINKER_DEBUG.stream(Serial);
  // 默认不开 debugAll，避免串口日志/额外开销增大掉线概率；需要调试时再放开下一行
  // BLINKER_DEBUG.debugAll();

  // WiFi 重连由 Blinker 库内部状态机管理（官方配网示例均不手动设置 persistent/autoReconnect），
  // 掉线后库内无限期自动重连，不擦凭证；这里不要再手动调 WiFi.persistent / setAutoReconnect。

  // 启动期先把信号脚钉成确定电平，避免浮空乱脉冲导致舵机上电自转
  pinMode(SERVO_PIN, OUTPUT);
  digitalWrite(SERVO_PIN, LOW);
  delay(300);  // 等芯片启动稳定后再接管舵机

  myServo.attach(SERVO_PIN, SERVO_MIN_PULSE, SERVO_MAX_PULSE);
  myServo.write(IDLE_ANGLE);
  currentAngle = IDLE_ANGLE;

  // 只传 auth：有存储凭证就直连，没有才进配网（EspTouch / ApConfig）
  Blinker.begin(auth);
  Blinker.attachHeartbeat(heartbeat);

  BtnReset.attach(cbReset);
  Btn90.attach(cb90);
  Btn180.attach(cb180);
  SliderAngle.attach(cbSlider);
  BtnPress.attach(cbPress);
  BtnReverse.attach(cbReverse);
  BtnForward.attach(cbForward);
  BtnBackward.attach(cbBackward);
  BtnStop.attach(cbStop);
  BtnReconfig.attach(cbReconfig);

#ifdef BLINKER_MIOT_LIGHT
  BlinkerMIOT.attachPowerState(miotPowerState);
  BlinkerMIOT.attachQuery(miotQuery);
#endif
}

void loop() {
  Blinker.run();   // 必须高频调用，负责心跳/重连/收指令
  updateAction();  // 推进按压状态机，不阻塞上面的通信
}
