# KaliOS · Tenlog D3 IDEX

完整的 **Tenlog D3 V2 / MB1 V3.1.1 (`HC32F460-PETB`)** 三层开源固件与控制生态：
- **Marlin 2.1.3（主板固件 V11）**：HC32F460 DDL、IDEX 双 X 独立挤出、双 Z 独立归零、E0/E1 独立脉冲、固件回抽 (`FWRETRACT`)、实时 Z 微调 (`BABYSTEPPING`)、`TL_CFG` SPI 实时参数回读。
- **ESP32-WROOM-32（网页控制台 + 100% 离线 3D WebGL 切片器）**：Mainsail 风格深色界面、无线 OTA (`/update`)、实时参数同步、零外网依赖内置 STL 切片器（支持 **螺旋体 Gyroid** / 网格 / 直线填充、IDEX 双喷头分层切换、Start G-code 模板、自适应预览窗、单层透视与 8 个常用预设模型 + 浏览器 IndexedDB 收藏）。
- **TJC4827X243_011R（480×272 串口触摸屏 V11）**：高对比度暗色工业界面、按键音效、直输入数字键盘、`T0/T1` 喷嘴切换、`自动` 持久化开关与连接状态指示。

---

## 仓库结构

```text
KaliOS-Tenlog-D3/
├── marlin/                  # 完整可编译 Marlin 2.1.3 + Tenlog D3 源码
│   ├── Marlin/Configuration.h
│   ├── Marlin/Configuration_adv.h
│   ├── Marlin/src/pins/hc32f4/pins_TENLOG_MB1_V3.h
│   ├── Marlin/src/lcd/extui/tenlog_tjc/   # 串口屏 + ESP32 SPI 驱动
│   └── tenlog_d3_changes.patch            # 相对官方 Marlin 2.1.3 的改动 diff
├── esp32-web/               # ESP32 网页控制台与内置离线 3D 切片器
│   ├── src/main.cpp
│   ├── mainsail_ui.html
│   ├── slicer.js
│   ├── include/             # PROGMEM gzip 静态资源头
│   ├── scripts/pack_ui.py   # 重新打包 HTML/JS 到 include/*.h
│   └── platformio.ini
├── tjc-hmi/                 # 淘晶驰 TJC4827X243_011R HMI V11 构建脚本
│   └── build_v11_project.py
├── models/                  # 8 个内置常用校准与鞋垫 STL 模型
├── LICENSE                  # GPL-3.0
└── README.md
```

---

## 核心特性

### 1. 主板固件 (`marlin/`)
- 适配 Tenlog D3 MB1 V3.1.1（`HC32F460-PETB`）引脚与 `M4_USART1` / `M4_SPI1` 通信驱动。
- 最低允许挤出温度 `EXTRUDE_MINTEMP 150` ℃，喷头最高温度 `HEATER_0/1_MAXTEMP 300` ℃。
- 独立 `E0 / E1` 步进脉冲、双 Z 独立限位归零、`M207/M208/M209` 固件回抽、`M290` 实时 Z 微调。
- `T0 S1 / T1 S1` 无动作切换坐标系（不触发喷嘴归位/移动）；打印中途换头保持 IDEX `DXC_AUTO_PARK_MODE` 自动停靠。
- V11 新增 `TL_CFG 1 / TL_CFG 2` SPI 回读指令，供网页端实时同步 `M503` 参数。

### 2. ESP32 网页控制台与离线切片 (`esp32-web/`)
- **100% 离线零云端依赖**：内置纯原生 WebGL1 3D 查看器与 FDM 切片引擎（gzip 仅 ~18 KB），无需 HTTPS 或外网。
- **三种填充样式**：`螺旋体 (Gyroid)`、`网格 (Grid)`、`直线 (±45°)`；顶/底实心皮（紫色 `#A78BFA`）与内部填充（绿色 `#34D399`）独立着色；支持 `仅看当前层` 切换与参数修改 180ms 自动防抖重切。
- **IDEX 双喷头分层切换**：支持规则如 `1-10:T0, 11+:T1`、独立 T0/T1 温度、开打与换头预挤出长度、自定义 `Start G-code` 模板（`{BED}` `{T0}` `{T1}` `{TOOL}` `{PURGE}` `{PURGE_X}`）。
- **自适应预览窗**：桌面端纵向 flex 撑满可视区，移动端 `clamp(260px,52vh,560px)` 缩放，`ResizeObserver` + `window.resize` 实时刷新 DPR。
- **8 个内置常用模型 + 浏览器本地收藏**：
  1. `insole_100mm_1mm.stl` — 鞋垫 `100×1mm` 透气样片（默认）
  2. `insole_250mm_3mm.stl` — 鞋垫 `250×3mm` 标准 40 码
  3. `gyroid_pad_60mm.stl` — 螺旋体缓冲垫 `60×60×6mm`
  4. `cube_20mm.stl` — `20mm` XYZ 校准方块
  5. `bed_level_5pt.stl` — 热床 5 点调平片 (`208mm`)
  6. `idex_align_m218.stl` — IDEX 双头对齐块 (`M218`，前 10 层 T0、11 层起 T1)
  7. `retract_tower.stl` — 回抽拉丝测试双塔 (`20mm` 跨距)
  8. `ring_30mm.stl` — 薄壁圆环 `Ø30×10mm`（流量/圆度）
  - 任意导入的 `.stl` 可点击「收藏」存入浏览器 IndexedDB（`KaliOS_Models`）。

### 3. WiFi 与安全说明
- 源码**不包含**任何硬编码家用 WiFi SSID/密码；未配置网络或连接失败时自动开启配网热点（`KaliOS-D3-...`），访问 `http://192.168.4.1/` 完成配网，凭据仅保存在 ESP32 NVS。
- `GET /wifi` 仅返回 `ssid / ip / rssi / mode`，不回传密码。

---

## 快速刷机（GitHub Releases）

前往本仓库 **Releases** 下载 `v1.0.0` 附件并核对 `SHA256SUMS.txt`：

1. **主板固件** (`marlin_tenlog_d3_v11_firmware.bin`)
   - 放入 FAT32 TF 卡的 `/user/firmware.bin`，断电插卡后上电自动升级。
2. **触摸屏 UI** (`KaliOS_TJC4827X243_011_V11.tft`)
   - 放入 FAT32 TF 卡根目录（确保仅有一个 `.tft` 文件），断电插屏幕卡槽上电自动刷入。
3. **ESP32 网页与切片固件** (`esp32_kalios_web_v1.0.0.bin`)
   - 浏览器打开设备「无线更新」页面（或 `POST /update`）直接 OTA 上传升级，支持双分区回滚。

---

## 从源码编译

### Marlin 2.1.3 主板固件
```bash
cd marlin
pio run -e HC32F460E_tenlog_d3
# 产物：.pio/build/HC32F460E_tenlog_d3/firmware.bin
```

### ESP32 网页控制台 + 离线切片器
```bash
cd esp32-web
# 修改 mainsail_ui.html 或 slicer.js 后先重新压缩打包：
python3 scripts/pack_ui.py
pio run
# 产物：.pio/build/esp32dev/firmware.bin
```

### TJC HMI V11 生成脚本
```bash
cd tjc-hmi
HMI_SRC=/path/to/v10_project HMI_DST=./v11_project python3 build_v11_project.py
# 生成后使用 USART HMI 1.68.3 编译输出 .tft
```

---

## 开源协议

因包含基于 **Marlin 2.1.3** 的衍生代码，本项目整体遵循 **[GPL-3.0](LICENSE)** 协议开源。
