# 项目问题与解决汇总

> 汇总本项目（STM32F429 仪表 + 2×STM32F103 节点 + CAN/UDS + OV2640 倒车影像 + HC-SR04 测距）
> 开发过程中遇到的全部问题、根因和解决方法。
>
> 按子系统分类；单条按"现象 → 根因 → 解决"组织。
> 摄像头专项的完整时间线见 [camera-debug-20261217.md](camera-debug-20261217.md)
> 和 [camera-debug-summary-20261217.md](camera-debug-summary-20261217.md)。

---

## 1. 显示（LTDC / SDRAM）

### 1.1 白屏/蓝屏 — SDRAM 没发初始化命令序列

**现象**：LTDC 配置正常，屏幕全白或全蓝；访问 `0xC0000000` 直接 HardFault。

**根因**：`HAL_SDRAM_Init()` 只写 SDCR/SDTR，不发 `CLK_ENABLE → PALL → AUTOREFRESH×8 → LOAD_MODE` 命令序列。

**解决**：在 `fmc.c` 的 `/*USER CODE BEGIN FMC_Init 2*/` 手动补上：

```c
cmd.CommandMode = FMC_SDRAM_CMD_CLK_ENABLE;
HAL_SDRAM_SendCommand(&hsdram1, &cmd, 0xFFFF);
HAL_Delay(1);
/* PALL → AUTOREFRESH ×8 → LOAD_MODE 0x230 */
HAL_SDRAM_ProgramRefreshRate(&hsdram1, 683);   /* 90MHz APB 时 */
```

---

### 1.2 LTDC 影子寄存器不重载 → 撕裂/残影/重影

**现象**：指针随机闪烁，撕裂、残影、重影交替；换缓冲策略/绘制算法都不解决。

**根因**：LTDC 的层寄存器（含 `LxCFBAR`）是**影子寄存器**，写入后必须触发重载：

| 触发位 | 生效时机 |
|---|---|
| `LTDC->SRCR = LTDC_SRCR_VBR` | 下一次垂直消隐 |
| `LTDC->SRCR = LTDC_SRCR_IMR` | 立即 |

**解决**：

```c
LTDC_Layer1->CFBAR = (uint32_t)new_buffer;
LTDC->SRCR = LTDC_SRCR_VBR;      /* 关键 */
```

---

### 1.3 弧带固定黑点 → 逐像素距离场

**现象**：仪表弧带上有规律的黑点，不随数值变化。

**根因**：用"每个角度画一条径向线"拼弧，1° 步进在小半径处弧长 < 1px，漏像素。

**解决**：改逐像素距离场填充：

```c
for (每个像素) {
    d2 = dx*dx + dy*dy;
    if (d2 < r_in² || d2 > r_out²) continue;
    a = fast_atan2_deg(dy, dx);      /* 整数近似 (ay*45)/(ax+ay/2) */
    if (在角度范围内) 上色;
}
```

---

### 1.4 写探测不可靠，必须读探测

**现象**：向 `0xD0000000`（Bank2）写不崩溃，误判该区域可用。

**根因**：写操作是缓冲的，总线错误延迟上报甚至静默；只有**读**能立即反映。

**解决**：`volatile uint32_t v = *(volatile uint32_t *)addr;`

---

### 1.5 显示双缓冲 + 脏矩形 + 背景存档

- `m_fb_a`（0xC0000000）与 `m_fb_b`（0xC0200000）交替作为前后台
- `m_front` = 当前显示；`m_fb` = 绘制目标；提交后交换
- `m_shadow`（0xC0100000）存静态背景，动态元素先用 `restore()` 恢复再绘制
- `dirty_sync` 在新前台提交后把脏矩形补到后台，避免重复全屏重绘

---

## 2. 工程 / 工具链

### 2.1 CubeMX 重新生成的坑

- `MX_LTDC_Init()` 会跑到 `MX_FMC_Init()` 前面 → 改 `.ioc` 的 `functionlistsort` 把 FMC 排前
- **非标准名字的 USER CODE 块不会被保留**，自定义代码必须放 `USER CODE 1/2/3`

### 2.2 文件编码：GBK / UTF-8 混用

- Keil 工程的 `.c` 多为 **GBK**，生成的库是 **UTF-8**
- 读写时按实际编码处理（Python `io.open(..., encoding='gbk')`），编译器两种都接受

### 2.3 误改宏导致 `modifiable lvalue` 编译错误

**现象**：`LTDC_CAR.c` 报 6 个 `#137: expression must be a modifiable lvalue`。
**根因**：`#define DIA_R_CX 360++`（多了 `++`）。
**解决**：改回 `360`。

---

## 3. 时钟 / CAN

### 3.1 PLL 168.75MHz → 180MHz

**现象**：APB1=42.1875MHz 时 500kbps 凑不出整数。
**解决**：PLLM=25、PLLN=360 → 180MHz，APB1=45MHz；`45/6/(1+11+3)=500k`。
（连带 PLLSAI N=144/R=4/DIVR=4、SDRAM 刷新 639→683）

### 3.2 CAN 进不了 Normal 模式（S5 错误）

**现象**：`HAL_CAN_Start()` 超时，state=5，发送计数 0。
**根因**：bxCAN 退出初始化需 RX 引脚连续 11 个隐性位；**阿波罗 PA11/PA12 与 USB 复用，跳线帽没拨到 CAN 侧**（或 P9 位置不对），RX 悬空被读成显性。
**解决**：
1. **P9 跳线拨到 CAN 侧**（根因）
2. RX 引脚内部上拉：`GPIO_InitStruct.Pull = GPIO_PULLUP;`

### 3.3 三节点 CAN 接线（F429 + 2×F103）

**阿波罗 V2（原理图第 3 页 "CAN&USB"）**：

| 项 | 说明 |
|---|---|
| 接口 | **P1**（2 针，丝印 `CAN`）：**pin1 = CANH，pin2 = CANL** |
| 收发器 | U6 = SIT1042T / TPT1051V |
| 终端电阻 | **R29 = 120Ω 板载**（CANH↔CANL） |
| 复用跳线 | **P9（USB/CAN，2×3）**：CAN 模式 = 上两行 **(1-3, 2-4)**；USB = 下两行 (3-5, 4-6) |

**F103 ×2**：各接一个 TJA1050 模块：

```
F103 PA12 → TJA1050 TX
F103 PA11 → TJA1050 RX
F103 5V   → VCC
F103 GND  → GND
TJA1050 CANH/CANL → 总线
```

TJA1050 模块自带 **120Ω（R6）**。

**总线**：CANH↔CANH、CANL↔CANL、**三块板 GND 共地**。

**终端电阻**：3×120Ω 并联 = 40Ω 偏小 → **拆掉中间节点（F103#1）的 R6** → 60Ω ✓（断电测 CANH↔CANL ≈ 60Ω）。

**波特率**：
- F429：APB1 45MHz → PSC=6，BS1=11，BS2=3 → 500k
- F103：APB1 36MHz → PSC=4，BS1=13，BS2=4 → 500k

### 3.4 `0x101` 解析只取更小值 → 距离不更新

**现象**：F103#2 OLED 显示 `D=2345mm` / `TX 0x101 OK`，但 F429 主屏底部一直红色。
**根因**：`app_car.c` 解析 0x101：

```c
if (d != 0xFFFF && d != 0 && d < s_ctx.obstacle_mm)
    s_ctx.obstacle_mm = d;      /* 只保留最小值 */
```

一旦测到过小值，`obstacle_mm` 再也回不来。
**解决**：直接取最新值 `s_ctx.obstacle_mm = d;`

### 3.5 20 秒周期的总线离线演示

F103#1 的 0x200 只在 20s 周期的 **0~13s** 发，13~19s 停发：
500ms 超时 → CAN 灯红 → 3s 后 FAULT 降级 → 20s 恢复。**正常演示行为**。

### 3.6 倒车影像联动

- `app_car.h`：`#define APP_ENABLE_RVC 1`
- 状态机：`NORMAL --(gear==R)--> RVC --(gear!=R)--> NORMAL`
- `RVC` → `CAR_SetMode(CAR_MODE_RVC)` → 主循环 `CAM_ShowFrame()`
- 挡位来源：`0x200` 的 **byte2**（P=0 R=1 N=2 D=3，与 `CAR_GEAR_*` 一致）

### 3.7 不用 CAN 调试倒车影像：`RVC_ONLY_TEST`

`cam_capture.h` 中 `#define RVC_ONLY_TEST 1`：
- `main.c` 跳过 `APP_Init/CAN_AppInit/UDS_Init`，主循环只调 `CAM_ShowFrame()`
- `rvc_guide_draw()` 用模拟距离循环 `400/1000/2000 mm`（每 2 秒）观察红/黄/绿
- 接回 CAN 时改回 `0`

---

## 4. 摄像头 OV2640 / DCMI

### 4.1 硬件连接与引脚

| 信号 | MCU 引脚 |
|---|---|
| D0~D7 | PC6/PC7/PC8/PC9/PC11/PD3/PB8/PB9（AF13） |
| PCLK / VSYNC / HREF | PA6 / PB7 / PH8 |
| XCLK | PA8（MCO1，HSE 25MHz） |
| SCCB SCL / SDA | PB4 / PB3（软件） |
| RESET | PA15 |
| PWDN | 板载 **PCF8574 的 P2**（I2C PH4/PH5，地址 0x40，写 0x40 → P2=0 才上电） |

### 4.2 SCCB 不是 I2C

写不检查 ACK；读按 0x60（写）/0x61（读）地址序列。PID=0x26，VER=0x42。

### 4.3 DCMI 状态寄存器位含义（F4）

- bit0 HSYNC、bit1 VSYNC：**引脚实时电平**（不是锁存标志）
- bit2 FNE：FIFO 非空
- **不要把 `SR=4` 当成 VSYNC 标志**（4 = FNE）

### 4.4 连续模式也必须等 VSYNC

ST AN5020：`CAPTURE=1` 后仍需等下一个 **VSYNC（start of frame）** 才开始采样。
→ 没有 VSYNC 时 `CHG=0` 是**正常现象**。

### 4.5 `COM7 |= 0x20` 是 CIF，不是 QVGA → VSYNC 消失

- `COM7_RES_UXGA=0x00`、`SVGA=0x40`、`CIF=0x20`、`ZOOM_EN=0x04`、`COLOR_BAR=0x02`
- 误写 `0x20` → **VSYNC 直接没了**
- 尺寸只用 `0x5A/0x5B/0x5C` 控制

### 4.6 尺寸寄存器是"实际值 ÷ 4"

初始化表 `{0x5A,0x90},{0x5B,0x2C},{0x5C,0x05}` → 1600×1200（UXGA）✓
320×240 → `0x50 / 0x3C / 0x00`

写成 `w & 0xFF` 会变 1280×960 → 帧约 800 行。

### 4.7 抓帧长度：320×240 RGB565 = 38400 个 32 位字

8 位 DCMI 每次读 DR 得 4 字节：
`320×240×2 = 153600 字节 = 38400 字`
之前写 `19200` 只抓了半帧（`N=19200, CHG=38400` 是误判来源）。

### 4.8 显示格式

必须按 `uint16_t` RGB565 逐像素拷贝，**不能把每个字节当灰度**。

### 4.9 DCMI 极性

最终配置：`PCKPOL=RISING`、`HSPOL=LOW`、`VSPOL=LOW`（对齐正点原子/野火例程）。
最初 `HSPOL=HIGH`、`PCKPOL=FALLING` 会采到消隐区/采样不稳。

### 4.10 最终根因：长排线信号完整性

**现象**：像素永远是 `ABAB`、32 位字偶发 bit7 翻转、横向色带、彩条也不对。
**根因**：**2×9 长白色延长排线**（以及更早的杜邦线）在 25MHz DVP 并口下信号完整性差/接触不良。
**解决**：**把 OV2640 模块直接插到主板 2×9 插座上（不用延长排线）→ 画面正常输出**。

> 排查中试过的（都不是根因）：XCLK 6.25/12.5/25MHz、PCLK 极性、COM2 驱动强度、
> 软件复位、重复 SCCB 写、完整 ST 初始化表、彩条模式。
> 教训：**并口+DVP 先怀疑走线，再看寄存器。**

### 4.11 调焦

OV2640 无自动对焦：对准高对比目标（有字的纸/键盘），缓慢旋镜头筒；调完复位重新上电。

### 4.12 帧率与撕裂

- 摄像头 VSYNC ≈ 15Hz（66ms/帧），屏幕 LTDC 60Hz → **流畅度受限于摄像头**
- 单缓冲直接写正在扫描的缓冲 → **撕裂**
- **解决**：双缓冲交替写两块显示缓冲（`CAR_FB_ADDR` / `0xC0200000`），`CFBAR + SRCR=VBR` 切换 → 撕裂消失

---

## 5. 倒车影像（RVC）显示与辅助线

### 5.1 缩放与显示

`CAM_ShowFrame()`：抓一帧 320×240 → **最近邻放大到 480×272** 写满屏 → 提交。

### 5.2 辅助线（倒车距离条）

`cam_capture.c` → `rvc_guide_draw(fb)`，每帧画在缩放后的画面上：

| 参数 | 值 | 说明 |
|---|---|---|
| `y_near` / `y_far` | 250 / 70 | 近端 / 远端（2.5m） |
| `hw_near` / `hw_far` | 200 / 70 | 梯形宽窄 |
| `dlist` | 2500 / 1500 / 600 mm | 绿 / 黄 / 红 分界 |
| `LW` / `LW_H` | 10 / 6 px | 竖线 / 横线线宽 |
| `DASH_ON` / `DASH_OFF` | 14 / 10 | 竖线虚线 |
| `RVC_GUIDE_FLIP` | 1 | 上下翻转（显示到屏幕另一边） |
| `seg` | `hw_far*60/100` = 42px | 横线两侧小段等长 |
| `band` | 40 | 底部动态色带高度 |

**几何要点**：
- 竖线是**虚线**（14 实 / 10 空）
- 横线只有**左右两小段**（中间留空），且红/黄/绿**等长 42px**
- **虚线从每条横线处重新起算**，保证横竖线交点实心相连（否则全局相位会在横线旁留空隙）

### 5.3 距离 → 颜色（动态色带）

```c
dist < 600      → 红 0xF800
dist < 1500     → 黄 0xFFE0
dist < 2500     → 绿 0x07E0
dist >= 2500    → 不画
dist == 0xFFFF / 0 → 不画
```

色带从近端**不透明渐变到透明**（`a = 255 - t*255/40`，与底层画面 `blend565` 混合）。
距离来自 `APP_GetDisplayData()`（CAN `0x101`）。

### 5.4 辅助线曾经"显示反了"

`RVC_GUIDE_FLIP = 1` 做上下镜像 `GY(y) = 271 - y`。
**现象**：第一次画出来在屏幕另一边/方向相反 → 加翻转开关。

### 5.5 横线形状

- 一开始整条贯穿左右 → 不对
- 参考图是**左右两小段、中间留空**；红/黄/绿等长
- 横线宽度 6px、竖线 10px

---

## 6. F103 距离节点（STM32_INCAR_Distance）

### 6.1 HC-SR04（GPIO 模式）

- **Trig=PA1、Echo=PA0（TIM2_CH1）**，OLED 软件 I2C PB8/PB9
- 触发：拉低→拉高 ≥10µs → 拉低；Echo 高电平脉宽 × 0.17 = mm
- 计时：`DWT->CYCCNT`（72MHz → 1µs = 72 计数）
- 超时：等 Echo 变高 20ms、等变低 60ms，超时返回 0 → mm=0xFFFF → OLED `----`

**注意点**：
- 循环里必须**重新读引脚**（`HC_SR04_IOState()` 放在 while 里），`volatile` 不会重新读
- 顺序：先等上升沿 → 记 `t_start` → 再等下降沿 → 记 `t_end`
- 手动调用 `HAL_TIM_IC_Start_IT`（如果用了捕获）
- 两次测量间隔 ≥200ms（`HAL_Delay(200)`）

### 6.2 量程（手册第 2 页）

| 项 | 值 |
|---|---|
| 测量范围 | **2 cm ~ 450 cm**（平整墙面） |
| 盲区 | 2 cm |
| 典型最远 | 4.5 m |
| 工作电压 | 3~5.5V |
| 周期 | ≥200ms |
| 芯片 | RCWL-9206（GPIO/UART/IIC 三合一） |

声速随温度变（0°C 330.45 / 20°C 342.62 / 40°C 354.85 m/s）→ 0~40°C 误差约 7%。

### 6.3 `D=---- mm / W=----- us` 的原因

`HC_SR04_DataReceive()` 返回 0（两个超时之一）→ OLED 显示 `----`。
常见：没回波（>4.5m、无反射面、角度偏）、盲区、供电不足、间隔 <200ms。

### 6.4 CAN 节点初始化

- 手动加 `can_node.c/.h`（PA11/PA12、PSC=4/BS1=13/BS2=4 → 500k、IDMASK 32bit 全通、FIFO0）
- `CAN_SendObstacle(mm)`：StdId **0x101**、DLC=2、**小端**；邮箱满直接放弃
- `stm32f1xx_hal_conf.h` 打开 `HAL_CAN_MODULE_ENABLED`；uvprojx 加入 `stm32f1xx_hal_can.c` 和 `can_node.c`

### 6.5 TIM2 输入捕获配置丢失

CubeMX 重新生成后 `tim.c` 里的 `sConfigIC` / `HAL_TIM_IC_ConfigChannel` 可能丢失 → 需要补回。

---

## 7. F103 整车节点（IN_CAR_STM32CAN）

### 7.1 报文

| 帧 | 内容 |
|---|---|
| `0x200`（100ms，0~13s） | speed_x100(2B LE)、gear(1B)、steer(1B)、rpm(2B LE)、fuel(1B)、coolant+40(1B) |
| `0x7E0` | UDS 请求 |
| `0x7E8` | UDS 响应（F429 发） |

### 7.2 UDS

服务 0x10/0x22/0x19/0x14/0x3E；物理寻址 0x7E0 / 0x7DF；负响应 `7F SID NRC`。
OLED 显示 REQ/RSP/NRC/DTC。

### 7.3 挡位按钮（PB0）

**接线**：PB0 ↔ 按钮 ↔ GND（内部上拉，按下=低）。

```c
uint8_t g_gear = 3U;       /* 0=P 1=R 2=N 3=D */

void Button_Init(void);     /* GPIOB 时钟 + PB0 输入上拉 */
static void Button_Tick(void);  /* 20ms 消抖，按下沿 P→R→N→D→P */

d[2] = g_gear;              /* 0x200 byte2 = 挡位 */
```
- 在 `MY_CAN_DataSend()` 开头调用 `Button_Tick()`
- OLED 第 2 行显示 `G: D`
- **去掉了原来"3~8 秒自动 R 挡"**

### 7.4 状态机里的挡位

F429：`0x200` 的 byte2 → `s_ctx.gear` → 状态机 `NORMAL↔RVC` → 倒车影像。

---

## 8. 调试方法论（最有效的几条）

| 做法 | 有效性 |
|---|---|
| **屏幕上叠加调试信息**（计数器/寄存器/字数） | ✅ 最有效 |
| 分级 LED 闪烁编码（1/8/9/14…）定位卡在哪一步 | ✅ |
| HardFault 里读 `CFSR` 判断精确/非精确总线错误 | ✅ |
| 内存地址可访问性用**读**探测 | ✅ |
| 写探测判断地址可访问性 | ❌（见 1.4） |
| **一次只改一个变量**（改完复位/重新上电） | ✅ |
| 大改动前先存快照（`snapshots\...`） | ✅ |
| **先检查硬件（跳线、排线、共地、终端电阻）再看软件** | ✅ |

**本项目最大的两条经验**：
1. **硬件先于软件**：摄像头"像素全错"绕了一大圈寄存器，根因是 **2×9 长排线**；
   CAN 进不了 Normal，根因是 **P9 跳线**。
2. **外设配置"写寄存器 ≠ 生效"**：LTDC 影子寄存器要 `SRCR` 重载；
   SDRAM 要命令序列；bxCAN 要 11 个隐性位。

---

## 9. 当前状态（2026-12-23）

| 功能 | 状态 |
|---|---|
| 480×272 双表仪表（LTDC + DMA2D） | ✅ 实机验证 |
| CAN 500kbps 三节点（F429 + 2×F103） | ✅ 实机验证 |
| UDS 诊断（0x10/0x22/0x19/0x14/0x3E） | ✅ 实机验证 |
| DTC / 故障降级 / 自愈 | ✅ 实机验证 |
| HC-SR04 测距 + OLED + CAN 0x101 | ✅ 实机验证 |
| OV2640 画像采集（320×240 RGB565） | ✅ 实机验证（**必须直插**） |
| 倒车影像（RVC 全屏 + 双缓冲无撕裂） | ✅ 实机验证 |
| 倒车辅助线（虚线 + 三色分段 + 动态渐变带） | ✅ 实机验证 |
| 挡位按钮（F103#1 PB0） | ✅ 已实现并编译通过 |
| 帧率提升（SVGA 基准等） | ⬜ 待做 |
| FCW 决策层（TTC + 迟滞） | ⬜ 待做 |

---

## 10. 参考路径（本地）

| 资料 | 路径 |
|---|---|
| 阿波罗 V2 资料 | `F:\百度网盘F\32\模块资料\【正点原子】阿波罗V2 STM32F429开发板\` |
| 官方摄像头例程 | `...\4，程序源码\4，程序源码\1，标准例程-寄存器版本\实验38 摄像头实验\` |
| 原理图 | `...\3，原理图\3，原理图\DNF429P_F767P_H743P V2.6.pdf` |
| IO 分配表 | `...\3，原理图\3，原理图\阿波罗V2 STM32F429开发板IO引脚分配表.xlsx` |
| HC-SR04 手册 | `F:\百度网盘F\32\模块资料\HC-SR04宽电压3-5.5V\相关资料\HC-SR04(2020款）.pdf` |
| TJA1050 模块 | `F:\百度网盘F\32\模块资料\1779346106737348\TJA1050\` |
| F429 工程 | `C:\Users\ASUS\Desktop\STM32Project\CubeMX\STM32F429_ONE\` |
| F103#1 工程 | `...\IN_CAR_STM32CAN\` |
| F103#2 工程 | `...\STM32_INCAR_Distance\` |

---

*本文档由调试记录整理，2026-12-23。*
