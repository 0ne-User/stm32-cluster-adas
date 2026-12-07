# 工具脚本

## gen_ltdc_car.py

仪表界面生成器。修改布局参数后运行，会重新生成 `LTDC_CAR.c/.h`。

```bash
python gen_ltdc_car.py
```

主要参数（脚本顶部）：

| 参数 | 含义 | 当前值 |
|---|---|---|
| `F_LABEL` / `F_NUM` | 字体源 | Roboto Regular / Black |
| 表盘圆心 | `DIA_L_CX` / `DIA_R_CX` | 120 / 360 |
| 蓝条周期 | `fmodf(..., 4.0f)` | 4° |
| 红区阈值 | `200.0f/260.0f`、`6.0f/8.0f` | 车速 200、转速 6 |

> 字体使用 **Roboto（Apache-2.0）**，生成的位图字模可以自由分发。

## ui_convert.py

把设计稿 PNG 转成 RGB565 的 C 数组，用于自定义背景。

```bash
python ui_convert.py design.png
```

输出 `ui_bg.c` / `ui_bg.h`，在 `CAR_Init()` 里 blit 到帧缓冲即可。
