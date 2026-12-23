# STM32 车载仪表 + ADAS 诊断系统

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)
[![MCU](https://img.shields.io/badge/MCU-STM32F429-blue.svg)]()
[![Display](https://img.shields.io/badge/Display-480x272%20RGB565-green.svg)]()
[![CAN](https://img.shields.io/badge/CAN-500kbps-orange.svg)]()
[![UDS](https://img.shields.io/badge/UDS-ISO14229-purple.svg)]()

一个**三节点**车载项目：

- **STM32F429IGT6** — 仪表 HMI + ADAS 节点（CAN/UDS + OV2640 倒车影像）
- **STM32F103C8T6 #1** — 整车 ECU 模拟（`0x200` 整车帧 + UDS 应答）
- **STM32F103C8T6 #2** — 超声波测距节点（HC-SR04 + OLED + `0x101` 距离帧）

三者通过 **500 kbps CAN 总线**通信，实现整车信号显示、UDS 诊断、故障码管理、
超声波测距、倒车影像和倒车辅助线。

**三块板实机验证，不是仿真。**

> **项目状态**：显示、CAN 通信、UDS 诊断、故障管理、超声波测距、
> OV2640 倒车影像（含倒车辅助线）已完成并实机验证；防撞预警（FCW）开发中。

![仪表界面](assets/cluster.jpg)

---

## 特性

### 显示
- 480×272 RGB565，**自绘**（不依赖 LVGL 等 GUI 库）
- 蓝色双表：车速 0~260 km/h、转速 0~8000 r/min
- 指针抗锯齿、刻度距离场绘制、蓝色刻度圈
- 车速 > 200 / 转速 > 6 进入红色警戒区
- 侧边油量、水温竖条，底部 ADAS 信息条（DIST / TTC / 报警 / 油量 / 水温 / CAN 灯）
- 双缓冲 + 脏矩形，无撕裂

### 通信
- bxCAN 500 kbps，标准帧
- `0x200` 整车帧（F103#1 → F429，100 ms）
- `0x101` 超声波距离帧（F103#2 → F429，200 ms，mm 小端）
- `0x100` / `0x102` 预留给 ADAS 报警/目标

### 诊断（UDS，ISO 14229）
- 服务：`0x10` 会话 / `0x22` 读 DID / `0x19` 读 DTC / `0x14` 清 DTC / `0x3E` 保持会话
- 寻址：`0x7E0` 物理请求、`0x7DF` 功能请求、`0x7E8` 响应
- 负响应：`7F SID NRC`

### 故障管理
- 通信超时判定（500 ms）、故障去抖（连续 5 次）
- DTC 状态位（testFailed / confirmed）
- 仪表降级显示 + 故障自愈

### 超声波测距（ADAS）
- HC-SR04（GPIO 模式），量程 2 cm ~ 4.5 m，DWT 计时
- 本地 OLED 显示 W（脉宽 µs）/ D（mm）/ TX 状态
- F429 收到 `0x101` 后显示 DIST（<500 mm 变红）

### 倒车影像（OV2640 + DCMI）
- OV2640 320×240 RGB565 采集（DCMI + DMA），约 15 fps
- 480×272 全屏显示（软件最近邻放大），双缓冲无撕裂
- **倒车辅助线**：
  - 梯形透视（近宽远窄），红/黄/绿按距离分段
  - 竖线 10 px、**虚线**（14 实 / 10 空）；横线 6 px、左右两小段（中间留空）
  - 交点处竖线实心连接
  - 底部**动态距离色带**：按实测距离选色（<0.6 m 红 / 0.6~1.5 m 黄 / 1.5~2.5 m 绿），从颜色渐变到透明
- 待机为仪表，收到 R 挡自动切入；离开 R 挡自动切回

### 挡位控制
- F103#1 的 **PB0 按钮**：按一下切一档 `P → R → N → D → P`
- R 挡通过 `0x200` byte2 发给 F429 → 状态机自动切倒车影像

---

## 硬件

| 部件 | 型号 | 说明 |
|---|---|---|
| 主控（ADAS/HMI 节点） | STM32F429IGT6 | 阿波罗开发板，180 MHz |
| ECU 节点 | STM32F103C8T6 | 最小系统板，72 MHz |
| 测距节点 | STM32F103C8T6 | 最小系统板，72 MHz |
| 显示屏 | 4.3" TFT 480×272 | RGB565，LTDC 驱动 |
| 摄像头 | OV2640 模块 | **直插主板 2×9 座**（不要用长排线） |
| 超声波 | HC-SR04 | 3~5.5 V，GPIO 模式 |
| CAN 收发器 | TJA1050 ×2 | 两块 F103 各一个；F429 板载 |
| 调试显示 | 0.96" OLED | F103#1 显示 UDS 请求/响应；F103#2 显示距离 |

完整清单见 [hardware/BOM.md](hardware/BOM.md)，接线见 [hardware/wiring.md](hardware/wiring.md)。

**CAN 接线要点**：
- F429 板载跳线 **P9 拨到 CAN 侧**（上两行 1-3、2-4），接口 **P1：1=CANH、2=CANL**
- 三块板 CANH↔CANH、CANL↔CANL，**GND 共地**
- 终端电阻：板载 R29 + TJA1050 模块 120 Ω，两端各一个（≈60 Ω）；中间节点拆掉

---

## 架构

```
┌──────────────────────────┐         ┌──────────────────────────┐
│  STM32F103C8T6 (ECU_B)   │         │  STM32F429IGT6 (ADAS)    │
│                          │         │                          │
│  100ms 整车帧 0x200  ────┼────────►│  中断 → 解析 → CarData    │
│  1s UDS 请求 0x7E0   ────┼────────►│  UDS 服务 → 0x7E8 响应    │
│  挡位按钮 PB0            │         │                          │
│  OLED 显示请求/响应  ◄───┼─────────┤                          │
└──────────────────────────┘         │        ↓                 │
                                     │  480×272 双表仪表         │
┌──────────────────────────┐         │  倒车影像 + 辅助线         │
│  STM32F103C8T6 (距离)    │         │                          │
│  200ms 距离帧 0x101  ────┼────────►│  状态机：仪表 ⇄ RVC       │
│  HC-SR04 + OLED          │         └──────────────────────────┘
└──────────────────────────┘                   ▲
                                     OV2640（DCMI，直插 2×9）
```

软件分层（F429）：

| 层 | 文件 | 职责 |
|---|---|---|
| 应用 | `app_car.c` | 状态机、软定时、超时降级、RVC |
| 服务 | `uds.c` / `dtc.c` | UDS 服务、故障码管理 |
| 驱动 | `can_app.c` / `LTDC_CAR.c` | CAN 收发、2D 绘制 |
| 摄像头 | `cam_test.c` / `cam_capture.c` | SCCB 初始化、DCMI 采集、RVC 缩放与辅助线 |
| 底层 | CubeMX 生成 | LTDC / FMC / CAN / DCMI / 时钟 |

详见 [docs/architecture.md](docs/architecture.md)。

---

## 快速开始

### 1. 生成底层代码

用 STM32CubeMX 打开 `firmware/adas-f429/STM32F429_ONE.ioc`，点击 **Generate Code**。
（本仓库不含 `Drivers/` 目录，需要这一步来还原 HAL 库）

### 2. 加入用户代码

把 `firmware/adas-f429/USER/` 里的文件加入 Keil 工程的 `USER` 组，
并在 `Options → C/C++ → Include Paths` 中加入 `..\USER`。

### 3. 编译烧录

```
Keil 打开 firmware/adas-f429/MDK-ARM/STM32F429_ONE.uvprojx
F7 编译 → F8 烧录
```

F103 侧同理：`firmware/ecu-f103/MDK-ARM/IN_CAR_STM32CAN.uvprojx`。

### 4. 接线

```
F429 P1-1 (CANH) ──── F103#1 模块 CANH ──── F103#2 模块 CANH
F429 P1-2 (CANL) ──── F103#1 模块 CANL ──── F103#2 模块 CANL
三块板 GND 共地
F429 摄像头直接插主板 2×9 摄像头座
```

⚠️ **F429 P9 跳线拨到 CAN 侧**（PA11/PA12 与 USB 复用）。

---

## 上电现象

| 时间 | F429 屏幕 | F103#1 OLED | F103#2 OLED |
|---|---|---|---|
| 0~1.2 s | 自检：全部指示亮起 | — | — |
| 1.2 s 后 | 双表指针按 F103 数据摆动 | `ECU_B RUN` | `Distance Node W=... D=...` |
| 每 3 s | — | 读转速 `RSP 62 01 02 XX` | `TX 0x101 OK` |
| 按 PB0（到 R 挡） | **切倒车影像 + 辅助线** | `G: R` | — |
| **13 s** | 指针停住 | `ECU_B STOP` | — |
| 16 s | 进入 FAULT：指针归零、CAN 灯红 | — | — |
| 15 s | — | **`DTC C1 01 00 09`** | — |
| 17 s | — | `RSP 54`（清除确认） | — |
| 19 s | — | `DTC NONE` | — |
| 20 s | 退出 FAULT，指针恢复 | `ECU_B RUN` | — |

这就是一条完整的诊断闭环：**故障注入 → 判定 → 记录 → 降级 → 读取 → 清除 → 自愈**。

---

## 目录结构

```
stm32-cluster-adas/
├── firmware/
│   ├── adas-f429/        主节点（仪表 + 诊断 + 摄像头）
│   │   ├── USER/         项目代码（app_car / LTDC_CAR / cam_capture / cam_test ...）
│   │   ├── Core/         CubeMX 生成
│   │   ├── MDK-ARM/      Keil 工程
│   │   └── *.ioc
│   ├── ecu-f103/         整车模拟节点（0x200 + UDS + 挡位按钮）
│   └── distance-f103/    超声波测距节点（HC-SR04 + OLED + 0x101）
├── tools/                UI 生成器、图片转换工具
├── hardware/             BOM、接线说明
├── docs/                 架构、踩坑、演示
└── assets/               截图
```

---

## 文档

- [架构说明](docs/architecture.md) — 系统框图、数据流、CAN 矩阵、UDS 服务表
- [踩坑记录](docs/pitfalls.md) — 9 个真实问题的根因和解决
- [问题与解决汇总](docs/troubleshooting.md) — 全项目问题总表（显示/CAN/摄像头/RVC/测距/按钮）
- [摄像头调试记录](docs/camera-debug-20261217.md) — OV2640 从像素全错到直插正常
- [摄像头调试总结](docs/camera-debug-summary-20261217.md)
- [演示脚本](docs/demo.md) — 3 分钟演示流程 + 面试问答准备
- [开发工作流](workflow/README.md) — 面向可构建 Keil 工程的 AI 编码闭环（构建、烧录门禁、证据、串口）

---

## 自定义界面

界面由 `tools/gen_ltdc_car.py` 生成，改参数即可调整布局、配色、字号：

```bash
python tools/gen_ltdc_car.py    # 重新生成 LTDC_CAR.c/.h
```

也支持用图片设计：`tools/ui_convert.py` 把 480×272 的 PNG 转成 C 数组。

---

## 路线图

- [x] SDRAM + LTDC 显示
- [x] 自绘双表仪表
- [x] CAN 应用报文（0x200）
- [x] UDS 诊断 + DTC
- [x] 超声波测距节点（0x101 + OLED）
- [x] OV2640 倒车影像 + 倒车辅助线
- [x] 挡位按钮（PB0，R 挡自动切倒车影像）
- [ ] 倒车影像帧率提升（SVGA 基准等）
- [ ] 防撞预警（FCW，TTC 分级 + 迟滞）
- [ ] FreeRTOS 迁移
- [ ] CAN E2E 保护（CRC + 计数器）

---

## 许可证

[MIT](LICENSE) — 可自由用于学习、商业项目。

第三方组件声明见 [NOTICE](NOTICE)：STM32 HAL（BSD-3）、CMSIS（Apache-2.0）、
Roboto 字体（Apache-2.0）。
