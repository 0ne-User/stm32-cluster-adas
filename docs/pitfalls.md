# 踩坑记录

按时间顺序，记录本项目中遇到的真实问题、根因和解决方法。

---

## 1. 白屏 / 蓝屏：SDRAM 没有初始化命令序列

**现象**：LTDC 配置正确，但屏幕全白或全蓝，无任何图像。

**排查过程**：
- 检查 LTDC 参数 → 正常
- 检查引脚 → 发现 20 根线中 13 根接错，修正后仍白屏
- 访问 `0xC0000000` 直接 HardFault

**根因**：`HAL_SDRAM_Init()` **只写 SDCR/SDTR 寄存器就返回**，不会发送
`CLK_ENABLE → PALL → AUTOREFRESH×8 → LOAD_MODE` 命令序列。
CubeMX 生成的代码同样缺失。结果 SDCLK 从未启动，任何访问 SDRAM 的操作都会触发 AHB 总线错误。

**解决**：在 `fmc.c` 的 `/* USER CODE BEGIN FMC_Init 2 */` 中手动补上命令序列：

```c
cmd.CommandMode = FMC_SDRAM_CMD_CLK_ENABLE;
HAL_SDRAM_SendCommand(&hsdram1, &cmd, 0xFFFF);
HAL_Delay(1);
/* PALL → AUTOREFRESH ×8 → LOAD_MODE 0x230 */
HAL_SDRAM_ProgramRefreshRate(&hsdram1, 683);   /* 90 MHz 时 */
```

**教训**：HAL 的 `Init()` 不等于"外设可以工作"，要读源码确认它做了什么。

---

## 2. 写探测不可靠，读探测才准

**现象**：向 `0xD0000000`（Bank2）写入不崩溃，误以为该区域可用。

**根因**：写操作是**缓冲的**，总线错误会延迟若干周期才上报，甚至被静默吞掉。
只有**读**操作能立即反映地址是否可访问。

**教训**：内存诊断一律用读探测：

```c
volatile uint32_t v = *(volatile uint32_t *)addr;   /* 立刻会 HardFault */
```

---

## 3. CubeMX 重新生成会覆盖 `main.c` 的初始化顺序

**现象**：每次重新生成，`MX_LTDC_Init()` 都跑到 `MX_FMC_Init()` 前面，
开机瞬间 LTDC 扫描未初始化的 SDRAM，闪一下花屏。

**解决**：修改 `.ioc` 里的 `ProjectManager.functionlistsort`，把 FMC 排到 LTDC 前面：

```
3-MX_FMC_Init-FMC-false-HAL-true,4-MX_LTDC_Init-LTDC-false-HAL-true
```

**另一个坑**：自定义命名的 `/* USER CODE BEGIN xxx */` 块（非标准名字）**不会被保留**。
所有要长期保留的代码必须放进标准块（`USER CODE 1/2/3`）。

---

## 4. CAN 一直进不了 Normal 模式（S5 错误）

**现象**：`HAL_CAN_Start()` 超时，`HAL_CAN_GetState()` 返回 5（ERROR），发送计数器一直是 0。

**根因**：bxCAN 退出初始化模式要求 **CAN_RX 引脚上连续 11 个隐性位**。
阿波罗板的 PA11/PA12 与 USB 复用，**跳线帽没拨到 CAN 侧**，
收发器 RXD 悬空被读成显性电平，`INAK` 位永远不清。

**解决**：
1. 把板上的 CAN/USB 跳线拨到 CAN 侧（这是根本原因）
2. 软件上可把 RX 引脚配置成上拉，让悬空时保持隐性：

```c
GPIO_InitStruct.Pin = GPIO_PIN_11;
GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
GPIO_InitStruct.Pull = GPIO_PULLUP;      /* 关键 */
GPIO_InitStruct.Alternate = GPIO_AF9_CAN1;
HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);
```

**诊断技巧**：在屏幕上显示 `HAL_CAN_GetState()` 和 `AddTxMessage` 的返回值，
一眼就能区分"初始化失败"和"发送失败"。

---

## 5. 时钟不对，CAN 波特率凑不出来

**现象**：想把 CAN 配成 500 kbps，但 APB1 = 42.1875 MHz 时，
`Prescaler × (1+BS1+BS2) = 84.375` 不是整数。

**根因**：PLLM=16 导致 SYSCLK = 168.75 MHz（不是标准的 180 MHz）。

**解决**：PLLM 改 25、PLLN 改 360 → 180 MHz，APB1 = 45 MHz，
`45 / 6 / 15 = 500 kbps` 精确。

**连带影响**：PLLSAI 要同步改（N=144 / R=4 / DIVR=4 仍得 9 MHz），
SDRAM 刷新计数从 639 改成 683。

---

## 6. 弧线出现固定黑点

**现象**：仪表弧带上有规律的黑色斑点，不随数值变化。

**根因**：用"每个角度画一条径向线"拼接弧带，1° 步进时小半径处的弧长只有 0.75 像素，
相邻线之间漏掉像素。

**解决**：改成**逐像素距离场填充**：

```c
for (每个像素) {
    d2 = dx*dx + dy*dy;
    if (d2 < r_in² || d2 > r_out²) continue;
    a = fast_atan2_deg(dy, dx);          /* 整数近似 */
    if (在角度范围内) 上色;
}
```

用整数 atan2 近似（`(ay*45)/(ax+ay/2)`）避免浮点开销。

---

## 7. 工程文件编码混乱

**现象**：用 `read` 工具读取 `.c` 文件报 "invalid UTF-8"。

**根因**：Keil 工程的 `.c` 是 **GBK**，而我生成的库是 **UTF-8**。

**解决**：读写时按文件实际编码处理，混用也可以，编译器两种都接受。

---

---

## 9. LTDC 影子寄存器没有重载（最隐蔽的一个）

**现象**：指针在屏幕上闪烁，表现为撕裂、扫描、残影、重影交替出现，位置和频率都不固定。
改缓冲策略、改绘制算法、改时序，都只能改变现象的形式，不能消除。

**根因**：STM32F4 的 LTDC **层寄存器（包括帧地址 LxCFBAR）是影子寄存器**。
往 LxCFBAR 写新地址，只是改了影子副本，**必须触发一次重载才会装载到实际寄存器**：

| 触发位 | 生效时机 |
|---|---|
| LTDC->SRCR = LTDC_SRCR_VBR | 下一次垂直消隐 |
| LTDC->SRCR = LTDC_SRCR_IMR | 立即 |

不触发重载时，新地址什么时候生效**完全不受控**——可能在一帧中间（撕裂），
可能拖到下一次无关的寄存器写入（残影、重影、切换错乱）。

**解决**：

`c
LTDC_Layer1->CFBAR = (uint32_t)new_buffer;
LTDC->SRCR = LTDC_SRCR_VBR;      /* 关键：明确要求消隐时装载 */
`

**教训**：
- 外设的影子寄存器不是 STM32 特有，LTDC、ADC、定时器都有；
- 写寄存器 ≠ 生效，要查参考手册确认**生效条件**；
- 当现象随机、不受控时，优先怀疑**时序/生效条件**，而不是算法。

---

## 8. 调试方法论

| 做法 | 有效性 |
|---|---|
| 分级 LED 闪烁编码（1/8/9/14…）定位卡在哪一步 | ✅ 有效 |
| 在 HardFault 里读取 `CFSR` 判断精确/非精确总线错误 | ✅ 有效 |
| 写探测判断地址可访问性 | ❌ 不可靠（见第 2 条） |
| 屏幕上叠加调试文字（计数器、状态码） | ✅ 最有效 |

**最有用的手段**：给显示库加一个 `CAR_DebugText(x, y, "TX 012 RX 003", color)`，
把运行时状态直接显示在屏幕上，比连调试器快得多。
