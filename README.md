# KaliOS · Tenlog D3 IDEX

> 给 **Tenlog D3 V2 / MB1 V3.1.1（HC32F460）** 双头独立挤出（IDEX）3D 打印机打造的现代三端开源改造方案：**暗色 Mainsail 风格网页控制台 + 浏览器 100% 离线 3D WebGL 切片器 + 4.3 寸高对比度触摸屏 V11 + Marlin 2.1.3 定制固件**。

![License: GPL-3.0](https://img.shields.io/badge/License-GPL--3.0-blue.svg)
![Marlin 2.1.3](https://img.shields.io/badge/Marlin-2.1.3--V11-orange.svg)
![ESP32](https://img.shields.io/badge/ESP32-Web%20%2B%20Offline%20Slicer-2E86DE.svg)
![TJC HMI](https://img.shields.io/badge/TJC%20HMI-480%C3%97272%20V11-3BA55D.svg)

无需树莓派、无需外网云端、无需装驱动软件——打开浏览器就能看模型、切 **螺旋体 (Gyroid)** 与 **IDEX 双头分层**刀路、实时调参、无线 OTA 升级。

![KaliOS 内置离线 3D 切片器 — 100×1mm 透气鞋垫螺旋体 (Gyroid) 刀路预览](docs/images/web_slicer_gyroid.png)

---

## 一、功能与界面全景

### 1.1 网页控制台（Web 后台仪表盘）

通过局域网浏览器访问设备 IP 即可掌控打印全流程。深色工业界面参考 Mainsail 布局，左侧固定导航，状态、温度与 G-code 终端实时刷新。

![KaliOS Web 控制台仪表盘](docs/images/web_dashboard.png)

- **打印任务管理**：进度条、暂停 / 继续 / 停止、打印中 **Z 轴实时微调（`M290`）**（±0.02 / ±0.05 mm）。
- **运动控制与无动作切头**：全轴/分轴归零、4 档步距点动、散热风扇与打印速率滑条；**`E0` / `E1` 切换发送 `T0 S1` / `T1 S1`**，仅切换当前挤出头与坐标系，**不会误触喷嘴归位撞件**（打印中途换头仍保留 IDEX 自动停靠保护）。
- **三路温度监控曲线**：E0 / E1（最高 300 ℃）与热床独立设定、PLA / PETG / ABS 一键预热、全部降温、实时三线温度曲线。
- **挤出控制与固件回抽**：自定义长度/速度挤出与退料（最低允许挤出温度 `150 ℃`），一键测试 **`G10` 固件回抽 / `G11` 恢复**。
- **独立 E0/E1 步进脉冲**：左右挤出头单独校准 `M92`，一键 `M500` 写入主板 EEPROM。
- **G-code 实时终端**：双向 SPI 通讯回显，直接发送任意 Marlin 指令排查。

### 1.2 机器配置后台（与 Marlin `M503` 实时同步）

切换「机器配置」页签后自动向主板请求 `TL_CFG 1 / TL_CFG 2`，把固件与 EEPROM 中的真实参数同步到表单，改完直接写回并持久化。

![KaliOS 机器配置后台 — M503 全量参数同步](docs/images/web_config.png)

- **轴参数表**：X / Y / Z / E0 / E1 的步进脉冲（`M92`）、最大速度（`M203`）、最大加速度（`M201`）。
- **规划与 IDEX 模式**：`M204` 打印/回抽/空走加速度、`M205` 拐角偏差、`M217` 换头抬升、`M605`（自动停靠 / 复制 / 镜像）。
- **双头与双 Z 偏移**：`M218` T1 X/Y/Z 偏移、`M206` 回零偏移、`M666` 双 Z 限位微调。
- **温控与回抽**：`M301` PID 参数与一键自动整定（`M303`）、断料检测（`M412`）、体积挤出（`M200`）、固件回抽（`M207 / M208 / M209`）。
- **安全 WiFi 配网与双分区 OTA**：网页直连输入 SSID/密码（`GET /wifi` 不回传密码）；「无线更新」页直接上传 `.bin` 升级 ESP32。

### 1.3 内置 100% 离线 3D WebGL 切片器

整个 3D 查看器与 FDM 切片引擎压缩后仅 **约 18 KB gzip**，直接由 ESP32 Flash 下发至浏览器本地运算——**零外网、零 HTTPS、零云端依赖**，断网也能流畅拖入 STL 直接切片打印。

| 3D 模型预览（自适应全高画布 + 常用预设） | IDEX 双喷头分层切片（T0 底座 + T1 上层） |
| :---: | :---: |
| ![3D 模型预览](docs/images/web_slicer_model.png) | ![IDEX 双头分层切片预览](docs/images/web_slicer_idex.png) |

- **真三维螺旋体填充（Gyroid）**：除 `直线 (±45°)` 和 `网格 (交叉)` 外，内置基于极小曲面 Marching Squares 的三维 **Gyroid 填充**；内部填充（**绿色 `#34D399`**）与顶/底实心封皮（**紫色 `#A78BFA`**）独立配色，支持 **`仅看当前层`** 逐层检查波形。
- **参数改动自动重切**：修改填充图案、填充密度、顶底层数、壁厚、层高、线宽或裙边后，180ms 防抖自动重新切片刷新刀路（≤150 层模型）。
- **IDEX 双喷头按层切换**：选择 `DUAL` 模式后可按层指定喷头（例如 `1-10:T0, 11+:T1`）、独立设定 T0/T1 温度、开打与换头预挤出长度，以及完全可编辑的 **`Start G-code` 模板**（支持 `{BED}` `{T0}` `{T1}` `{TOOL}` `{PURGE}` `{PURGE_X}` 占位符）。
- **自适应视口**：桌面端自动撑满可视高度，手机/窄屏自动按 `clamp(260px,52vh,560px)` 缩放，通过 `ResizeObserver` + `window.resize` 实时维持高清 DPR。
- **浏览器本地模型收藏**：导入的任意 `.stl` 可点击 **`收藏`** 存入浏览器 IndexedDB（`KaliOS_Models`），下次打开离线即可选用，不占用 ESP32 存储。

#### 内置 8 个常用模型（`models/` 目录同步提供独立 STL）

| 模型名称 | 尺寸 (mm) | 默认模式 / 推荐设置 | 用途说明 |
|---|---|---|---|
| **鞋垫 100×1mm (透气样片)**（默认） | `38.3 × 100.0 × 1.0` | `T0` / Gyroid / 顶底层 `0` | 直接展示 5 层全透气螺旋体，方便对比填充样式 |
| **鞋垫 250×3mm (标准40码)** | `95.9 × 250.0 × 3.0` | `T0` / Gyroid / 顶底层 `0` | 成人 40 码透气鞋垫（15 层），需封皮将顶底层改 `≥1` |
| **螺旋体缓冲垫 60×60×6mm** | `60.0 × 60.0 × 6.0` | `T0` / Gyroid / 顶底层 `0` | TPU / PLA 软硬度与螺旋体回弹测试垫片 |
| **20mm XYZ 校准方块** | `20.0 × 20.0 × 20.0` | `T0` / Gyroid / 顶底层 `3` | 标准尺寸与步进脉冲校准 |
| **热床 5 点调平片 (208mm)** | `208.0 × 208.0 × 0.4` | `T0` / 直线 / 顶底层 `2` | 两层五点调平，验证首层附着与双 Z 水平 |
| **IDEX 双头对齐块 (M218)** | `30.0 × 30.0 × 4.0` | `DUAL` `1-10:T0, 11+:T1` | 下半 T0、上半 T1，测量上下错位精准校准 `M218` |
| **回抽拉丝测试双塔 (20mm)** | `40.0 × 12.0 × 20.0` | `T0` / 网格 / 顶底层 `2` | 20mm 跨距双塔，调校固件回抽 `M207 / M208` |
| **薄壁圆环 Ø30×10mm** | `30.0 × 30.0 × 10.0` | `T0` / Gyroid / 顶底层 `2` | 外径 30 / 内径 22 mm，检查皮带张紧圆度与流量 |

### 1.4 机载 4.3 寸触摸屏 UI V11（前端交互）

针对 `TJC4827X243_011R`（480×272 分辨率，180° 倒装）重新设计的高对比度暗色界面。所有交互页均配备按下态高亮切片图与短促蜂鸣反馈（`printh 07`），温度与脉冲参数支持直输数字键盘。

![KaliOS TJC4827X243_011R 机载触摸屏 V11 六大核心页面](docs/images/hmi_v11_showcase.png)

- **主仪表盘**：E0 / E1 / 热床大字号读数、实时坐标与双头脉冲、连接态徽标（`V11 已连接 / 未连接`）。
- **温度与风扇**：直输数字键盘设定温度，预设 PLA / PETG / ABS，一键 `退料 200°C`。
- **运动与双头**：分轴/全轴归零、步距切换高亮、`切 T0 / 切 T1` 同步状态。
- **机器配置 & 偏移校准**：独立修改 E0 / E1 脉冲（`M92`）、T1 X/Y 偏移（`M218`）、双 Z 微调（`M666`）。
- **固件回抽与挤出**：可调 `M207 / M208`、`自动: 开/关` 持久化切换，内置 **`T0 喷嘴 / T1 喷嘴`** 快捷切换。
- **WiFi 网络配置**：屏幕上直接输入 SSID 与密码配网，实时回显 IP。

### 1.5 三端联动架构

```mermaid
flowchart LR
    B["浏览器 (PC / 手机)<br/>WebGL 离线切片 + IndexedDB"]
    E["ESP32-WROOM-32<br/>Web 控制台 / Gzip 资源 / OTA"]
    M["HC32F460 主板<br/>Marlin 2.1.3 V11 (IDEX)"]
    T["TJC 480×272 触摸屏<br/>HMI V11"]

    B <-->|"HTTP / Gzip (~18 KB slicer.js)"| E
    E <-->|"SPI1 (VSPI)<br/>G-code / 文件直传 / TL_CFG"| M
    M <-->|"USART1 串口<br/>实时状态 / 指令 / 蜂鸣"| T
```

---

## 二、安装与部署指南

### 2.1 硬件与环境准备

| 组件 | 规格要求 |
|---|---|
| 3D 打印机主板 | Tenlog D3 V2 / MB1 V3.1.1（`HC32F460-PETB`） |
| WiFi 无线模块 | ESP32-WROOM-32（`4MB Flash`，`min_spiffs.csv` 双 OTA 分区） |
| 串口触摸屏 | 淘晶驰 `TJC4827X243_011R`（480×272，180° 倒装） |
| 刷机存储卡 | FAT32 格式 TF 卡（建议 ≤ 32 GB，4096 字节簇大小） |
| （仅二次编译） | VS Code + PlatformIO CLI、`Python 3.10+`、USART HMI `1.68.3`（Windows） |

---

### 2.2 快速刷机部署（推荐 · 5 分钟上手）

直接前往 [**GitHub Releases `v1.0.0`**](https://github.com/zhangbo010/KaliOS-Tenlog-D3/releases/tag/v1.0.0) 下载以下 3 个成品固件及 `SHA256SUMS.txt`：

- `marlin_tenlog_d3_v11_firmware.bin`（主板固件）
- `KaliOS_TJC4827X243_011_V11.tft`（触摸屏 UI 固件）
- `esp32_kalios_web_v1.0.0.bin`（ESP32 网页与离线切片固件）

#### 第 1 步：刷写主板固件（Marlin 2.1.3 V11）
1. 在 FAT32 TF 卡中新建 `/user/` 文件夹，将 `marlin_tenlog_d3_v11_firmware.bin` **重命名为 `firmware.bin`** 后放入 `/user/firmware.bin`。
2. 打印机**完全断电**，插入 TF 卡到主板卡槽，重新上电等待约 10–15 秒完成自动升级。
3. 升级完成后连接终端发送 `M115` 确认版本为 `V11`，**首次升级建议执行一次恢复出厂默认值并保存**：
   ```gcode
   M502
   M500
   ```
   > ⚠ 如之前手动微调过 `M92` 脉冲或 `M218` 双头偏移，请先发 `M503` 记录旧值，刷完再填回。

#### 第 2 步：刷写触摸屏固件（TJC HMI V11）
1. 准备一张空的 FAT32 TF 卡，将 `KaliOS_TJC4827X243_011_V11.tft` 放入**根目录**（务必保证根目录只有这一个 `.tft` 文件）。
2. 断电插入**触摸屏背面的 TF 卡槽**，上电后屏幕自动进入蓝底刷写进度条，提示 `Update Successed!`。
3. **再次断电 → 拔出 TF 卡 → 重新上电**，等待数秒看到主界面显示 **`V11 已连接`** 即完成。

#### 第 3 步：刷写 ESP32 固件
- **已有旧版 Web 控制台（推荐）**：浏览器打开原设备 IP → 左侧「无线更新」→ 选择 `esp32_kalios_web_v1.0.0.bin` → 上传，等待约 8 秒自动重启即可。
- **首次空白模块烧录**：使用 USB 转串口接 ESP32，通过 PlatformIO 或 `esptool.py` 烧录（完整编译与烧录命令见下方 [2.4](#24-从源码编译与二次开发)）。

#### 第 4 步：首次 WiFi 配网
1. 源码不含任何硬编码家用 WiFi 信息。首次上电后 ESP32 会开启热点：**`KaliOS-D3-...`**。
2. 手机或电脑连接该热点，浏览器打开 **`http://192.168.4.1/`**。
3. 在「机器配置 → WiFi 网络配置」（或触摸屏「WiFi 配网」页）输入家庭 2.4GHz WiFi 的 SSID 与密码，点击连接并重启。
4. 重启后从触摸屏或路由器后台查看分配的 IP，用浏览器访问 `http://<设备IP>/` 即可开始使用。

---

### 2.3 首次开机推荐校准流程（配合内置模型）

按以下顺序用网页「在线切片」里内置的模型依次校准，半小时内即可调出高质量双色打印效果：

1. **全轴归零检查**：在仪表盘点击「全归零」，确认 X / X2 / Y / Z / Z1 限位与方向均正常。
2. **热床水平与双 Z**：选择内置 **`热床 5 点调平片 (208mm)`** → 切片打印，观察 5 个方块的挤压一致性，用 `M666 Z...` 微调双 Z 限位。
3. **双头偏移（IDEX）**：选择内置 **`IDEX 双头对齐块 (M218)`** → 默认 `1-10:T0, 11+:T1` 切片打印，测量上层 T1 方块相对下层 T0 底座的 X/Y 错位，写入「机器配置 → `M218`」并 `M500` 保存。
4. **尺寸与挤出脉冲**：打印 **`20mm XYZ 校准方块`** 与 **`薄壁圆环 Ø30×10mm`**，校准 `M92` E0/E1 独立脉冲与流量。
5. **固件回抽去拉丝**：打印 **`回抽拉丝测试双塔 (20mm)`**，在屏幕或网页调整 `M207 / M208` 回抽长度与速度。

---

### 2.4 从源码编译与二次开发

```bash
git clone https://github.com/zhangbo010/KaliOS-Tenlog-D3.git
cd KaliOS-Tenlog-D3
```

#### 编译 Marlin 2.1.3 主板固件
```bash
cd marlin
pio run -e HC32F460E_tenlog_d3
# 输出：.pio/build/HC32F460E_tenlog_d3/firmware.bin
```

#### 编译 / 打包 ESP32 网页控制台与离线切片器
```bash
cd esp32-web
# 修改 mainsail_ui.html 或 slicer.js 后，先重新压缩生成 PROGMEM 头文件：
python3 scripts/pack_ui.py
# 编译固件：
pio run
# 首次串口烧录：
pio run -t upload
# 后续也可直接 HTTP OTA 无线升级：
curl -F "file=@.pio/build/esp32dev/firmware.bin" http://<设备IP>/update
```

#### 修改与编译 TJC 触摸屏 UI V11
本仓库 `tjc-hmi/` 目录已完整收录结构化工程源文件（`tjc-hmi/project/`，含 `hmi.toml`、`program.s`、12 个页面逻辑与事件脚本以及全部 480×272 切片图）和界面生成脚本 `tjc-hmi/build_v11_project.py`：
```bash
cd tjc-hmi
# 从上一版工程重新生成 V11 高对比度切片图与页面脚本：
HMI_SRC=/path/to/v10_project HMI_DST=./v11_project python3 build_v11_project.py
```
使用 **USART HMI 1.68.3**（Windows）打开工程编译输出 `.tft` 后，按 [第 2 步](#第-2-步刷写触摸屏固件tjc-hmi-v11) 刷入屏幕即可（现成编译好的 `KaliOS_TJC4827X243_011_V11.tft` 已挂载在 Releases `v1.0.0`）。

---

### 2.5 常见问题排查（FAQ）

<details>
<summary><b>Q1：打开「在线切片」看不到 8 个内置模型下拉框？</b></summary>

`v1.0.0` 早期固件曾对 `/slicer.js` 启用 1 小时缓存。请确认已更新到最新 ESP32 固件（`Cache-Control: no-cache, no-store, must-revalidate` + `?v=20261228c`），然后在浏览器按一次 **强制刷新**（macOS `Cmd+Shift+R` / Windows `Ctrl+Shift+R`）。
</details>

<details>
<summary><b>Q2：为什么 1mm 鞋垫切完看不到螺旋体填充图案？</b></summary>

1mm 模型在 0.2mm 层高下共 5 层。如果顶底层数 ≥ 1，L0/L4 会被紫色实心封皮盖住。将 **「顶底层数」设为 `0`**（默认载入鞋垫时已自动设为 `0`），并勾选滑条旁的 **「仅看当前层」** 即可清晰看到每一层的绿色 Gyroid 波形。
</details>

<details>
<summary><b>Q3：切换 T0 / T1 时喷嘴会不会自己乱跑？</b></summary>

网页端 `E0` / `E1` 按钮与切片 `Start G-code` 中 `G28` 后的切头指令均已使用 **`T0 S1` / `T1 S1`**（Marlin `no_move` 参数），仅切换活动喷头与坐标系偏移，不触发喷嘴 X/Y/Z 移动。打印中途双色换头仍使用普通 `T0` / `T1`，保障 `DXC_AUTO_PARK_MODE` 自动停靠安全。
</details>

<details>
<summary><b>Q4：网页端「切片并上传」提示未检测到 TF 卡？</b></summary>

切片 G-code 需要通过 SPI 写入**主板上的 FAT32 TF 卡**（不是屏幕上的卡槽）。请确保主板卡槽已插入 TF 卡并能被识别（左下角显示 `SD: 已挂载`）；也可先点击「下载 `.gcode`」存到电脑备用。
</details>

<details>
<summary><b>Q5：浏览器无法打开内置的 3D 画布，提示 WebGL 不可用？</b></summary>

请使用现代浏览器（Chrome / Edge / Safari / Firefox）并开启硬件加速。即使 WebGL 不可用，切片引擎依然会在 2D 俯视模式下正常完成切片与上传打印。
</details>

---

## 三、仓库目录结构

```text
KaliOS-Tenlog-D3/
├── docs/images/              # 网页控制台、离线切片器与触摸屏实景截图
├── marlin/                   # 完整可编译 Marlin 2.1.3 + Tenlog D3 V11 源码
│   ├── Marlin/Configuration.h
│   ├── Marlin/Configuration_adv.h
│   ├── Marlin/src/pins/hc32f4/pins_TENLOG_MB1_V3.h
│   ├── Marlin/src/lcd/extui/tenlog_tjc/   # 串口屏 + ESP32 SPI 通信驱动
│   └── tenlog_d3_changes.patch            # 相对官方 Marlin 2.1.3 的改动 diff
├── esp32-web/                # ESP32 网页控制台与离线 3D WebGL 切片器
│   ├── src/main.cpp
│   ├── mainsail_ui.html
│   ├── slicer.js
│   ├── include/              # PROGMEM gzip 静态资源头
│   ├── scripts/pack_ui.py    # 一键压缩打包 HTML/JS -> include/*.h
│   └── platformio.ini
├── tjc-hmi/                  # 淘晶驰 TJC4827X243_011R 触摸屏 UI V11
│   ├── project/              # 完整结构化工程（hmi.toml / 12 页脚本 / 24 张切片图）
│   └── build_v11_project.py  # 高对比度暗色 UI 切片与事件脚本生成器
├── models/                   # 8 个内置常用校准与鞋垫独立 STL 文件
├── LICENSE                   # GPL-3.0
└── README.md
```

---

## 开源协议与致谢

- 因包含基于 **[Marlin 2.1.3](https://github.com/MarlinFirmware/Marlin)** 的衍生代码，本项目整体遵循 **[GPL-3.0](LICENSE)** 协议开源。
- 网页暗色界面设计参考 **[Mainsail](https://github.com/mainsail-crew/mainsail)**，欢迎提 Issue 或 PR 共同改进 Tenlog D3 生态！
