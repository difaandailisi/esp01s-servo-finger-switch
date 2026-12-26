# esp01s-servo-finger-switch

ESP8266（ESP-01S）+ SG90 9g 舵机做的**远程手指开关**：用点灯科技（Blinker）云端中转，手机 App / 小爱（米家）语音控制舵机物理按压实体按键，适合远程按一下电脑电源键、墙面开关、按钮等。

- 成本低、结构简单：一块 ESP-01S + 一个 9g 舵机 + 3D 打印支架
- WiFi 不写死在代码里：首次上电热点配网，凭证存 EEPROM，之后直连
- App 面板可手动物理定位角度，也可点动按压；支持自动化 / 触发器 / 语音

> 本仓库固件为自行改写版；3D 打印模型参考原 B 站教程作者的云盘文件，详见文末致谢。

---

## 一、硬件清单

| 元件 | 说明 |
|---|---|
| ESP-01S（ESP8266） | WiFi 模组 |
| SG90 9g 舵机 | 物理按压执行件 |
| 10cm 母对母杜邦线 | 连线 |
| Micro USB 母座转 DIP-5P 模块 | 调试 / 供电转接（脱机可不用） |
| 插针、注塑铜螺母镶嵌件、304 螺丝 | 装配 |
| 3D 打印件 | 见 `models/`（底座 / 上盖 / 上盖固定 / 按键） |

详细元件与采购链接见 `docs/手指开关采购清单.xlsx`。

---

## 二、仓库结构

```
esp01s-servo-finger-switch/
├── firmware/
│   └── finger_switch_v2.ino      # 点灯 Blinker 固件（自行改写版）
├── models/                       # 3D 打印 STL
│   ├── 底座.STL
│   ├── 上盖.STL
│   ├── 上盖固定.STL
│   └── 按键.STL
├── app-config/
│   ├── 点灯App配置说明.md         # App 组件 / 触发器 / actions / 排查
│   ├── 界面配置_配对版.json        # 完整 11 组件配对版
│   ├── 界面配置_精简测试.json
│   └── 界面配置_最小测试.json
├── wiring/                       # 接线图 SVG
│   ├── 手指开关接线图_脱机无TTL.svg   # 成品脱机接法（推荐）
│   ├── 手指开关接线图_含TTL小板.svg  # 调试阶段：USB TTL 给模组供电 + 串口
│   ├── 手指开关接线图_无AMS_TTL供电.svg
│   ├── 手指开关接线图_含AMS1117.svg
│   └── 手指开关接线图.svg
├── docs/
│   ├── 使用说明.md                  # 软件上手与日常操作（App / 小爱 / 自动化 / 排查）
│   └── 手指开关采购清单.xlsx
├── LICENSE                       # MIT
└── README.md
```

---

## 三、编译与烧录

### 环境

- Arduino IDE / arduino-cli
- ESP8266 板级支持包（ESP8266 core，实测 3.1.1）
- 点灯科技 Blinker 库（Arduino 库管理器安装）

### 步骤

1. 打开 `firmware/finger_switch_v2.ino`。
2. 在点灯 App 里生成独立设备，把得到的 **12 位密钥**填入：
   ```cpp
   char auth[] = "YOUR_12_DIGIT_BLINKER_KEY";
   ```
3. 板型选 Generic ESP8266 Module，Flash 1MB，编译。
4. 进下载模式烧录：先把 IO0 接 GND，再上电；烧完断开 IO0→GND，重新上电启动正常固件。
5. 首次上电进入 ApConfig 热点配网，按 App 指引连上 WiFi。

### 固件参数（顶部宏定义，按实物标定）

| 宏 | 含义 |
|---|---|
| `IDLE_ANGLE` | 空闲位（手指离开按键） |
| `PRESS_ANGLE` | 按压位 |
| `REVERSE_ANGLE` | 反向按压位 |
| `PRESS_HOLD_MS` | 按住保持时间（电源键建议 400~500ms） |
| `SERVO_MIN_PULSE / SERVO_MAX_PULSE` | 舵机 0° / 180° 脉宽 |

---

## 四、接线概览

- **脱机运行（推荐，无 USB TTL）**：见 `wiring/手指开关接线图_脱机无TTL.svg`
  - 供电小板 5V → 舵机红线 + 3.3V 稳压 IN；稳压 OUT 3.3V → 模组 VCC
  - 舵机橙/黄线 → 模组 IO2；所有 GND 共地
- **调试阶段（USB TTL 小板）**：见 `wiring/手指开关接线图_含TTL小板.svg`
  - TTL 小板 3V3 → 模组 VCC，TXD/RXD 交叉，GND 共地；舵机 5V 另接供电小板

> 注意：ESP-01S 的 VCC 只能进 **3.3V**，5V 不能直接压到模组 VCC 引脚，否则会烧芯片；舵机红线、USB 5V 都不要接到模组 VCC 脚。

---

## 五、软件使用（App / 小爱）

上手与日常操作见 `docs/使用说明.md`：安装点灯 App → 添加设备拿密钥 → 首次配网 → 面板操作 → 米家小爱绑定 → 自动化 / 定时。

需要逐项对照固件键名、配置触发器（`switch` / `angle` / `mode`）和动作指令时，见 `app-config/点灯App配置说明.md`；面板配置直接用 `app-config/界面配置_配对版.json`。

---

## 六、已知限制

- 固件没有位置反馈，不知道物理开关当前是开是关；App / 语音显示的 on/off 是软件记录状态。
- 点动切换：开、关都触发一次按压，不区分当前状态。
- 语音能否绑定同步取决于点灯云端桥接，需在对应 App 实测。
- 本版不做实体按键；重配网在线时点 `btn-reconfig`，掉线只能串口擦除重刷。

---

## 致谢与出处

- 方案参考 B 站教程：《10 元硬件成本自制远程手指开关 + 小爱 + 小度 + 天猫精灵控制》，UP 主「德玛西亚没有塔」，视频 BV1yB421z7WB。
- 3D 打印模型与采购清单来自原作者随视频分享的云盘资料；本仓库固件为自行改写，模型文件转载仅作复现参考，如需商用请联系原作者取得授权。

## License

MIT License，详见 `LICENSE`。
