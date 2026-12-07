# -*- coding: utf-8 -*-
"""生成 v3 版 LTDC_CAR.c/.h —— 蓝色双表（奔驰/运动风）"""
import io
import os
from PIL import Image, ImageDraw, ImageFont

OUT = r"C:\Users\ASUS\Desktop\STM32Project\CubeMX\STM32F429_ONE\USER"
F_LABEL = r"C:\Windows\Fonts\Roboto-Regular.ttf"
F_NUM = r"C:\Windows\Fonts\Roboto-Black.ttf"


def glyph(ch, cw, chh, path, size, dy=0):
    cell = Image.new("L", (cw, chh), 0)
    d = ImageDraw.Draw(cell)
    f = ImageFont.truetype(path, size)
    d.text((cw / 2.0, chh / 2.0 + dy), ch, font=f, fill=255, anchor="mm")
    px = cell.load()
    bytes_per_row = (cw + 7) // 8
    data = bytearray()
    for row in range(chh):
        acc, nb = 0, 0
        for col in range(cw):
            acc = (acc << 1) | (1 if px[col, row] > 110 else 0)
            nb += 1
            if nb == 8:
                data.append(acc)
                acc, nb = 0, 0
        if nb:
            data.append(acc << (8 - nb))
        # 补齐整字节
        while len(data) < (row + 1) * bytes_per_row:
            data.append(0)
    return bytes(data)


f8 = [glyph(chr(c), 8, 16, F_LABEL, 15) for c in range(32, 127)]
BIG_CHARS = "0123456789. "
fbig = [glyph(c, 28, 36, F_NUM, 26, 1) for c in BIG_CHARS]


def fmt(data, per_line=12):
    lines = []
    for i in range(0, len(data), per_line):
        lines.append("    " + ", ".join("0x%02X" % b for b in data[i:i + per_line]) + ",")
    return "\n".join(lines)


font8_c = "\n".join(
    "    {   /* '%s' */\n%s\n    }," % (chr(32 + i).replace("\\", "\\\\").replace("*/", "* /"), fmt(f8[i]))
    for i in range(len(f8)))
fontbig_c = "\n".join(
    "    {   /* '%s' */\n%s\n    }," % (c if c != " " else "sp", fmt(fbig[i]))
    for i, c in enumerate(BIG_CHARS))

HEADER = r'''/**
  ******************************************************************************
  * @file    LTDC_CAR.h
  * @brief   480x272 车载仪表显示库（v3：蓝色双表风格）
  ******************************************************************************
  */
#ifndef __LTDC_CAR_H
#define __LTDC_CAR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define CAR_LCD_W          480
#define CAR_LCD_H          272
#define CAR_FB_ADDR        0xC0000000U
#define CAR_SHADOW_ADDR    0xC0100000U

#define CAR_GEAR_P         0
#define CAR_GEAR_R         1
#define CAR_GEAR_N         2
#define CAR_GEAR_D         3

#define CAR_ALARM_NONE     0
#define CAR_ALARM_L1       1
#define CAR_ALARM_L2       2
#define CAR_ALARM_L3       3

typedef enum
{
    CAR_MODE_CLUSTER = 0,
    CAR_MODE_RVC
} CarMode;

typedef struct
{
    uint16_t speed_kph;
    uint16_t rpm;
    uint8_t  fuel_pct;
    uint8_t  gear;
    int8_t   coolant_c;

    uint8_t  alarm_level;
    uint8_t  sys_state;
    uint16_t obstacle_mm;
    uint16_t min_ttc_ms;
    uint8_t  can_online;

    uint8_t  rvc_active;
} CarData;

void  CAR_Init(void);
void  CAR_SetData(const CarData *data);
void  CAR_Tick(uint32_t now_ms);
void  CAR_SetMode(CarMode mode);
CarMode CAR_GetMode(void);
void  CAR_Clear(uint16_t color565);
uint16_t *CAR_GetFrameBuffer(void);
void  CAR_DebugText(int x, int y, const char *s, uint16_t color565);
void  CAR_ShowImage(const uint16_t *src, uint16_t w, uint16_t h);

/* 诊断 */
uint32_t CAR_GetVsyncCount(void);
uint32_t CAR_GetUnderrunCount(void);

#ifdef __cplusplus
}
#endif
#endif /* __LTDC_CAR_H */
'''

CODE = r'''/**
  ******************************************************************************
  * @file    LTDC_CAR.c
  * @brief   480x272 车载仪表显示库（v3：蓝色双表风格）
  ******************************************************************************
  * 层次（每只表，从内到外）：
  *   黑色中心 -> 蓝色光晕 -> 刻度数字 -> 白刻度 -> 白色弧线 -> 蓝色点圈
  ******************************************************************************
  */

#include "LTDC_CAR.h"
#include <string.h>
#include <math.h>
#include "stm32f4xx_hal.h"

/* ============================ 布局 ============================ */
#define DIA_L_CX      120
#define DIA_R_CX      360
#define DIA_CY        128

#define D_R_GLOW_IN   34
#define D_R_GLOW_OUT  58
#define D_R_NUM       71
#define D_R_TICK_MIN  86
#define D_R_TICK_MAJ  80
#define D_R_TICK_OUT  91
#define D_R_ARC       92
#define D_R_ARC2      93
#define D_R_DOT_IN    98
#define D_R_DOT_OUT   101
#define D_R_NEEDLE    76

#define D_A0          210.0f   /* 起始角（左下） */
#define D_A1         (-30.0f)  /* 终止角（右下） */

#define SPD_MAX       260
#define SPEED_EASE    5       /* 每帧追赶 1/5，约 20 帧到位 */
#define RPM_EASE      5
#define RPM_MAX       8000

/* 动态矩形 */
#define R_NDL_L_X     (DIA_L_CX - D_R_NEEDLE - 2)
#define R_NDL_L_Y     (DIA_CY - D_R_NEEDLE - 2)
#define R_NDL_W       (D_R_NEEDLE * 2 + 4)
#define R_NDL_H       (D_R_NEEDLE * 2 + 4)

#define R_VAL_L_X     (DIA_L_CX - 45)
#define R_VAL_L_Y     (DIA_CY + 40)
#define R_VAL_W       90
#define R_VAL_H       40

#define R_VAL_R_X     (DIA_R_CX - 45)

#define R_FUEL_X      4
#define R_FUEL_Y      70
#define R_FUEL_W      8
#define R_FUEL_H      120

#define R_TEMP_X      469
#define R_TEMP_Y      70

#define R_BOT_Y       244
#define R_BOT_H       22

/* ============================ 颜色 ============================ */
#define C_BLACK       (uint16_t)0x0000
#define C_WHITE       (uint16_t)0xFFFF
#define C_WHITE2      (uint16_t)0xEF7D
#define C_GRAY        (uint16_t)0x8C71
#define C_GRAY_D      (uint16_t)0x5AEB
#define C_BLUE        (uint16_t)0x04DF
#define C_BLUE_D      (uint16_t)0x0159
#define C_DOTBLUE     (uint16_t)0x01B0
#define C_RED         (uint16_t)0xD8C4
#define C_GREEN       (uint16_t)0x06EC
#define C_AMBER       (uint16_t)0xFC43
#define C_LTBLUE      (uint16_t)0x7D3F

/* DMA2D 常量 */
#define CAR_DMA2D_M2M          0x00000000U
#define CAR_DMA2D_R2M          0x00030000U
#define CAR_DMA2D_RGB565       0x00000002U

/* ============================ 状态 ============================ */
#define CAR_FB2_ADDR   0xC0200000U

static uint16_t *m_fb_a   = (uint16_t *)CAR_FB_ADDR;
static uint16_t *m_fb_b   = (uint16_t *)CAR_FB2_ADDR;
static uint16_t *m_fb     = (uint16_t *)CAR_FB_ADDR;   /* 绘制目标（后台） */
static uint16_t *m_front  = (uint16_t *)CAR_FB_ADDR;   /* 当前显示（前台） */
static uint16_t *m_shadow = (uint16_t *)CAR_SHADOW_ADDR;
static uint8_t   m_sync_pending = 0;

/* 脏矩形 */
#define DIRTY_MAX   16
static int16_t m_dx[DIRTY_MAX], m_dy[DIRTY_MAX];
static int16_t m_dw[DIRTY_MAX], m_dh[DIRTY_MAX];
static uint8_t m_dn;

static void dirty_reset(void) { m_dn = 0; }

static void dirty_add(int x, int y, int w, int h)
{
    if ((w <= 0) || (h <= 0) || (m_dn >= DIRTY_MAX)) return;
    m_dx[m_dn] = (int16_t)x; m_dy[m_dn] = (int16_t)y;
    m_dw[m_dn] = (int16_t)w; m_dh[m_dn] = (int16_t)h;
    m_dn++;
}

static CarData  m_data;
static CarMode  m_mode = CAR_MODE_CLUSTER;
static uint8_t  m_dma2d_ok = 0;

static struct
{
    uint32_t speed, rpm, fuel, gear, alarm, dist, ttc, can;
} m_last;

/* 场同步标志：LTDC 行中断（第 0 行）置 1 */
static volatile uint8_t m_vsync_flag = 0;
static uint32_t m_vsync_cnt   = 0;   /* 场同步次数 */
static uint32_t m_under_cnt   = 0;   /* LTDC FIFO 欠载次数 */
static uint8_t  m_vdes_last   = 0;   /* 上一帧的 VDES 状态 */

/* 插值显示的当前值（会平滑追赶目标） */
static uint16_t m_disp_speed = 0;
static uint16_t m_disp_rpm   = 0;

/* 指针旧位置（用于擦除） */
static int m_ndl_l_old = 0x7FFF;
static int m_ndl_r_old = 0x7FFF;

/* ============================ 字模 ============================ */
static const uint8_t s_font8[95][16] =
{
__FONT8__
};

static const uint8_t s_fontbig[12][144] =
{
__FONTBIG__
};

/* ============================ DMA2D ============================ */
static void dma2d_init(void)
{
    __HAL_RCC_DMA2D_CLK_ENABLE();
    m_dma2d_ok = 1;
}

static void dma2d_wait(void)
{
    uint32_t guard = 0x200000;
    while ((DMA2D->CR & DMA2D_CR_START) && guard--) { }
}

static void dma2d_fill(int x, int y, int w, int h, uint16_t color)
{
    if (w <= 0 || h <= 0) return;
    DMA2D->CR      = CAR_DMA2D_R2M;
    DMA2D->OPFCCR  = CAR_DMA2D_RGB565;
    DMA2D->OCOLR   = color;
    DMA2D->OMAR    = (uint32_t)(m_fb + (uint32_t)y * CAR_LCD_W + x);
    DMA2D->OOR     = (uint32_t)(CAR_LCD_W - w);
    DMA2D->NLR     = ((uint32_t)w << 16) | (uint32_t)h;
    DMA2D->CR     |= DMA2D_CR_START;
    dma2d_wait();
}

static void dma2d_copy_rect(const uint16_t *src, int sx, int sy,
                            int dx, int dy, int w, int h)
{
    if (w <= 0 || h <= 0) return;
    DMA2D->CR      = CAR_DMA2D_M2M;
    DMA2D->FGPFCCR = CAR_DMA2D_RGB565;
    DMA2D->OPFCCR  = CAR_DMA2D_RGB565;
    DMA2D->FGMAR   = (uint32_t)(src + (uint32_t)sy * CAR_LCD_W + sx);
    DMA2D->FGOR    = (uint32_t)(CAR_LCD_W - w);
    DMA2D->OMAR    = (uint32_t)(m_fb + (uint32_t)dy * CAR_LCD_W + dx);
    DMA2D->OOR     = (uint32_t)(CAR_LCD_W - w);
    DMA2D->NLR     = ((uint32_t)w << 16) | (uint32_t)h;
    DMA2D->CR     |= DMA2D_CR_START;
    dma2d_wait();
}

static void fill_rect(int x, int y, int w, int h, uint16_t c)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > CAR_LCD_W) w = CAR_LCD_W - x;
    if (y + h > CAR_LCD_H) h = CAR_LCD_H - y;
    if (w <= 0 || h <= 0) return;

    if (m_dma2d_ok) dma2d_fill(x, y, w, h, c);
    else
    {
        for (int j = 0; j < h; j++)
        {
            uint16_t *row = m_fb + (uint32_t)(y + j) * CAR_LCD_W + x;
            for (int i = 0; i < w; i++) row[i] = c;
        }
    }
}

static void restore(int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > CAR_LCD_W) w = CAR_LCD_W - x;
    if (y + h > CAR_LCD_H) h = CAR_LCD_H - y;
    if (w <= 0 || h <= 0) return;

    if (m_dma2d_ok) dma2d_copy_rect(m_shadow, x, y, x, y, w, h);
    else
    {
        for (int j = 0; j < h; j++)
        {
            memcpy(m_fb + (uint32_t)(y + j) * CAR_LCD_W + x,
                   m_shadow + (uint32_t)(y + j) * CAR_LCD_W + x,
                   (size_t)w * 2);
        }
    }
}

/* ============================ 基础绘制 ============================ */
static inline void put_pixel(int x, int y, uint16_t c)
{
    if ((unsigned)x >= CAR_LCD_W || (unsigned)y >= CAR_LCD_H) return;
    m_fb[(uint32_t)y * CAR_LCD_W + x] = c;
}

static void draw_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 - x0, dy = y1 - y0;
    int ax = (dx < 0) ? -dx : dx;
    int ay = (dy < 0) ? -dy : dy;
    int sx = (dx < 0) ? -1 : 1;
    int sy = (dy < 0) ? -1 : 1;
    int err = ax - ay;

    while (1)
    {
        put_pixel(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -ay) { err -= ay; x0 += sx; }
        if (e2 <  ax) { err += ax; y0 += sy; }
    }
}



/* 角度（度）-> 坐标，逆时针为正 */
static void polar(int cx, int cy, int r, float deg, int *x, int *y)
{
    float rad = deg * 3.14159265f / 180.0f;
    *x = cx + (int)(r * cosf(rad));
    *y = cy - (int)(r * sinf(rad));
}

static float dial_angle(float frac)
{
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    return D_A0 + (D_A1 - D_A0) * frac;
}

/* ============================ 文字 ============================ */
static void draw_char8(int x, int y, char ch, uint16_t fg)
{
    if (ch < 32 || ch > 126) return;
    const uint8_t *bm = s_font8[(uint8_t)ch - 32];
    for (int row = 0; row < 16; row++)
    {
        uint8_t bits = bm[row];
        for (int col = 0; col < 8; col++)
        {
            if (bits & (0x80 >> col)) put_pixel(x + col, y + row, fg);
        }
    }
}

static void draw_text8(int x, int y, const char *s, uint16_t fg)
{
    while (*s)
    {
        draw_char8(x, y, *s++, fg);
        x += 8;
    }
}


/* 28x36 大数字：0-9 '.' ' ' */
static int big_index(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c == '.') return 10;
    return 11;
}

static void draw_char_big(int x, int y, char c, uint16_t fg)
{
    const uint8_t *bm = s_fontbig[big_index(c)];
    for (int row = 0; row < 36; row++)
    {
        for (int col = 0; col < 28; col++)
        {
            if (bm[row * 4 + (col >> 3)] & (0x80 >> (col & 7)))
            {
                put_pixel(x + col, y + row, fg);
            }
        }
    }
}

/* 居中绘制大数字串 */
static void draw_big_center(int cx, int y, const char *s, uint16_t fg)
{
    int n = 0;
    const char *p = s;
    while (*p++) n++;

    int w = n * 22;
    int x = cx - w / 2;
    p = s;
    while (*p)
    {
        draw_char_big(x, y, *p++, fg);
        x += 22;
    }
}

/* ============================ 表盘静态 ============================ */
static void dial_glow(int cx, int cy)
{
    int x0 = cx - D_R_GLOW_OUT;
    int x1 = cx + D_R_GLOW_OUT;
    int y0 = cy - D_R_GLOW_OUT;
    int y1 = cy + D_R_GLOW_OUT;

    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= CAR_LCD_W) x1 = CAR_LCD_W - 1;
    if (y1 >= CAR_LCD_H) y1 = CAR_LCD_H - 1;

    const float r_in = (float)D_R_GLOW_IN;
    const float r_out = (float)D_R_GLOW_OUT;

    for (int y = y0; y <= y1; y++)
    {
        int dy = cy - y;
        uint16_t *row = m_fb + (uint32_t)y * CAR_LCD_W;

        for (int x = x0; x <= x1; x++)
        {
            int dx = x - cx;
            float d = sqrtf((float)(dx * dx + dy * dy));

            if (d < r_in || d > r_out) continue;

            float t = (d - r_in) / (r_out - r_in);
            float radial = (1.0f - t) * (1.0f - t);

            /* 角度调制：底部最亮 */
            float a = atan2f((float)dy, (float)dx) * 57.29578f;
            if (a < 0.0f) a += 360.0f;

            /* 底部开口处平滑淡出（给数字留出黑底） */
            float fade = 1.0f;
            if (a > 200.0f && a < 340.0f)
            {
                float k = (a - 200.0f) / 140.0f;
                fade = 1.0f - 4.0f * k * (1.0f - k);
            }

            float ang_br = 0.5f + 0.5f * cosf((a - 270.0f) * 3.14159265f / 180.0f);
            ang_br = 0.20f + 0.80f * ang_br;

            float v = radial * ang_br * fade * 0.78f;

            int r = 0;
            int g = (int)(v * 42.0f);
            int b = (int)(v * 232.0f);

            if (r > 31) r = 31;
            if (g < 0) g = 0;
            if (g > 63) g = 63;
            if (b > 31) b = 31;

            row[x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

/* 前向声明：混合函数在后面定义 */
static void blend_pixel(int x, int y, uint16_t c, uint8_t a);

/* 覆盖率裁剪到 0..1 */
static inline float cov_clamp(float v)
{
    if (v <= 0.0f) return 0.0f;
    if (v >= 1.0f) return 1.0f;
    return v;
}

/* 弧线 + 刻度 + 蓝点圈：逐像素距离场 + 抗锯齿软边 */
static void dial_rings(int cx, int cy, int red_from_deg)
{
    const int R_OUT = D_R_DOT_OUT + 2;       /* 覆盖到蓝点圈外沿 */
    const int R_IN  = D_R_TICK_MAJ - 3;

    for (int y = cy - R_OUT; y <= cy + R_OUT; y++)
    {
        if ((unsigned)y >= CAR_LCD_H) continue;

        int dy = cy - y;
        uint16_t *row = m_fb + (uint32_t)y * CAR_LCD_W;

        for (int x = cx - R_OUT; x <= cx + R_OUT; x++)
        {
            if ((unsigned)x >= CAR_LCD_W) continue;

            int dx = x - cx;
            int d2 = dx * dx + dy * dy;

            if ((d2 < R_IN * R_IN) || (d2 > R_OUT * R_OUT)) continue;

            float d = sqrtf((float)d2);

            float a = atan2f((float)dy, (float)dx) * 57.29578f;
            if (a < 0.0f) a += 360.0f;
            if ((a > 210.0f) && (a < 330.0f)) continue;

            float ang_deg = (a > 210.0f) ? (a - 360.0f) : a;
            int   red     = (ang_deg <= (float)red_from_deg) ? 1 : 0;

            /* ---------- 蓝色刻度圈 97~102，周期 3°，亮 1.7° ---------- */
            if ((d >= (float)D_R_DOT_IN - 1.0f) && (d <= (float)D_R_DOT_OUT + 1.0f))
            {
                float cr = fminf(d - ((float)D_R_DOT_IN - 1.0f),
                                 ((float)D_R_DOT_OUT + 1.0f) - d);
                cr = cov_clamp(cr);

                float ph     = fmodf(a + 360.0f, 4.0f);
                float margin = (ph < 1.0f) ? (1.0f - ph) : (ph - 1.0f);
                float ca     = cov_clamp(margin * d * 0.01745329f + 0.5f);

                float cov = fminf(cr, ca);
                if (cov > 0.0f)
                {
                    uint16_t c = red ? C_RED : C_DOTBLUE;
                    if (cov >= 0.99f) row[x] = c;
                    else blend_pixel(x, y, c, (uint8_t)(cov * 255.0f));
                }
                continue;
            }

            /* ---------- 白色弧线：中心 92.5，半宽 1.0 ---------- */
            {
                float da = fabsf(d - 92.5f);
                if (da <= 1.6f)
                {
                    float cov = cov_clamp(1.0f - da + 0.5f);
                    if (cov > 0.0f)
                    {
                        uint16_t c = red ? C_RED : C_WHITE2;
                        if (cov >= 0.99f) row[x] = c;
                        else blend_pixel(x, y, c, (uint8_t)(cov * 255.0f));
                    }
                    continue;
                }
            }

            /* ---------- 白色刻度 ---------- */
            if ((d >= (float)D_R_TICK_MAJ - 1.5f) && (d <= (float)D_R_TICK_OUT + 0.5f))
            {
                float cr = fminf(d - ((float)D_R_TICK_MAJ - 1.5f),
                                 ((float)D_R_TICK_OUT + 0.5f) - d);
                cr = cov_clamp(cr);

                float stepm  = 30.0f;
                float k      = (210.0f - ang_deg) / stepm;
                float kk     = floorf(k + 0.5f);
                float dmaj   = fabsf(ang_deg - (210.0f - kk * stepm));
                float len    = dmaj * d * 0.01745329f;
                float covm   = cov_clamp(1.5f - len + 0.5f);

                float cov = 0.0f;

                if (covm > 0.0f)
                {
                    cov = fminf(cr, covm);
                }
                else if (k > 0.0f)
                {
                    float km   = k + 0.5f;
                    float kkm  = floorf(km + 0.5f);
                    float dmin = fabsf(ang_deg - (210.0f - kkm * stepm));
                    float lenm = dmin * d * 0.01745329f;
                    float covi = cov_clamp(0.8f - lenm + 0.5f);

                    if (covi > 0.0f) cov = fminf(cr, covi);
                }

                if (cov > 0.0f)
                {
                    uint16_t c = red ? C_RED : C_WHITE;
                    if (cov >= 0.99f) row[x] = c;
                    else blend_pixel(x, y, c, (uint8_t)(cov * 255.0f));
                }
                continue;
            }
        }
    }
}

static void dial_static(int cx, int cy, int vmax, int major_step, int label_step,
                        float red_from)
{
    /* 蓝色光晕 */
    dial_glow(cx, cy);


    /* 弧线 + 刻度：距离场绘制 */
    {
        int red_deg = (int)(210.0f - 240.0f * (float)red_from);
        dial_rings(cx, cy, red_deg);
    }

    /* 刻度数字 */
    {
        int nmaj = vmax / major_step;
        for (int v = 0; v <= vmax; v += label_step)
        {
            float f = (float)v / (float)vmax;
            float a = dial_angle(f);

            char b[4];
            int n = 0;
            if (v == 0) b[n++] = '0';
            else
            {
                int t = v;
                char tmp[4];
                int k = 0;
                while (t) { tmp[k++] = (char)('0' + t % 10); t /= 10; }
                while (k) b[n++] = tmp[--k];
            }
            b[n] = 0;

            int tx, ty;
            polar(cx, cy, D_R_NUM, a, &tx, &ty);
            draw_text8(tx - (n * 8) / 2, ty - 8, b,
                       (f >= (float)red_from) ? C_RED : C_WHITE);
        }
        (void)nmaj;
    }
}

/* 整数缓动：每次逼近 diff/div，至少走 1 */
static int ease(int cur, int target, int div)
{
    int diff = target - cur;
    if (diff == 0) return cur;
    int step = diff / div;
    if (step == 0) step = (diff > 0) ? 1 : -1;
    return cur + step;
}

/* ============================ 指针 ============================ */
/* 指针包围盒（按角度算，含中心毂和 AA 余量） */
static void needle_bbox(int cx, int cy, float frac, int *bx, int *by, int *bw, int *bh)
{
    float a = dial_angle(frac) * 3.14159265f / 180.0f;
    float ca = cosf(a), sa = sinf(a);

    float px1 = cx + (float)D_R_NEEDLE * ca, py1 = cy - (float)D_R_NEEDLE * sa;
    float px2 = cx - 15.0f * ca,             py2 = cy + 15.0f * sa;

    float minx = fminf(fminf(px1, px2), (float)cx) - 12.0f;
    float maxx = fmaxf(fmaxf(px1, px2), (float)cx) + 12.0f;
    float miny = fminf(fminf(py1, py2), (float)cy) - 12.0f;
    float maxy = fmaxf(fmaxf(py1, py2), (float)cy) + 12.0f;

    *bx = (int)minx;
    *by = (int)miny;
    *bw = (int)(maxx - minx) + 1;
    *bh = (int)(maxy - miny) + 1;
}

/* RGB565 像素混合：a = 0..255 */
static void blend_pixel(int x, int y, uint16_t c, uint8_t a)
{
    if ((unsigned)x >= CAR_LCD_W || (unsigned)y >= CAR_LCD_H) return;

    uint16_t *p = &m_fb[(uint32_t)y * CAR_LCD_W + x];
    uint16_t d = *p;

    int dr = (d >> 11) & 0x1F, dg = (d >> 5) & 0x3F, db = d & 0x1F;
    int sr = (c >> 11) & 0x1F, sg = (c >> 5) & 0x3F, sb = c & 0x1F;

    int r = dr + ((sr - dr) * (int)a) / 255;
    int g = dg + ((sg - dg) * (int)a) / 255;
    int b = db + ((sb - db) * (int)a) / 255;

    *p = (uint16_t)((r << 11) | (g << 5) | b);
}

/* 软边指针：包围盒内逐像素算"到指针轴的真实距离"，边缘连续无断点 */
static void needle_render(int cx, int cy, float frac, uint16_t color)
{
    float a  = dial_angle(frac) * 3.14159265f / 180.0f;
    float ux = cosf(a),  uy = -sinf(a);   /* 轴向单位向量 */
    float vx = -uy,      vy = ux;         /* 垂直方向 */

    int bx, by, bw, bh;
    needle_bbox(cx, cy, frac, &bx, &by, &bw, &bh);

    const float L  = (float)D_R_NEEDLE;
    const float B  = 15.0f;
    const float W0 = 4.5f;
    const float WT = 0.5f;
    const float WB = 3.5f;

    for (int y = by; y < by + bh; y++)
    {
        if ((unsigned)y >= CAR_LCD_H) continue;

        float dy = (float)(y - cy);

        for (int x = bx; x < bx + bw; x++)
        {
            if ((unsigned)x >= CAR_LCD_W) continue;

            float dx = (float)(x - cx);

            float u = dx * ux + dy * uy;
            float v = dx * vx + dy * vy;

            float half;

            if ((u >= 0.0f) && (u <= L))
            {
                half = W0 + (WT - W0) * (u / L);
            }
            else if ((u < 0.0f) && (u >= -B))
            {
                half = W0 + (WB - W0) * (-u / B);
            }
            else
            {
                continue;
            }

            float cov = half - fabsf(v) + 0.5f;
            if (cov <= 0.0f) continue;

            if (cov >= 1.0f) put_pixel(x, y, color);
            else             blend_pixel(x, y, color, (uint8_t)(cov * 255.0f));
        }
    }
}

/* 中心毂：软边圆环 */
static void draw_hub(int cx, int cy)
{
    for (int y = -11; y <= 11; y++)
    {
        for (int x = -11; x <= 11; x++)
        {
            float d = sqrtf((float)(x * x + y * y));
            if (d > 10.5f) continue;

            uint16_t c;
            if (d > 7.5f)      c = C_GRAY_D;
            else if (d > 3.0f) c = C_BLACK;
            else               c = C_WHITE2;

            float cov = 10.5f - d;
            if (cov > 1.0f) cov = 1.0f;

            if (cov >= 0.99f) put_pixel(cx + x, cy + y, c);
            else              blend_pixel(cx + x, cy + y, c, (uint8_t)(cov * 255.0f));
        }
    }
}

/* 擦旧针 + 画新针 + 中心毂
   直接恢复包围盒而不是逐像素擦：双缓冲下缓冲内容比"上一帧角度"旧两帧，
   逐像素擦会擦错位置留下残影 */
static void update_needle(int cx, int cy, uint32_t value, uint32_t vmax,
                          int *old_frac, int ndl_x, int ndl_y)
{
    int frac = (int)((value * 1000U) / vmax);
    int bx, by, bw, bh;

    (void)ndl_x;
    (void)ndl_y;

    if (frac == *old_frac) return;

    /* 指针大跳变（自检结束/故障归零/恢复）时整屏同步一次，
       把后台缓冲里残留的旧指针彻底清掉 */
    {
        int delta = frac - *old_frac;
        if (delta < 0) delta = -delta;

        if ((*old_frac < 0) || (delta > 40))
        {
            dirty_add(0, 0, CAR_LCD_W, CAR_LCD_H);
        }
    }

    /* 旧位置：恢复背景 */
    if ((*old_frac >= 0) && (*old_frac <= 1000))
    {
        needle_bbox(cx, cy, (float)(*old_frac) / 1000.0f, &bx, &by, &bw, &bh);
        restore(bx, by, bw, bh);
    }

    /* 新位置：也先恢复一次，清掉任何可能的残留 */
    needle_bbox(cx, cy, (float)frac / 1000.0f, &bx, &by, &bw, &bh);
    restore(bx, by, bw, bh);

    needle_render(cx, cy, (float)frac / 1000.0f, C_WHITE);
    draw_hub(cx, cy);

    needle_bbox(cx, cy, (float)frac / 1000.0f, &bx, &by, &bw, &bh);
    dirty_add(bx, by, bw, bh);


    *old_frac = frac;
}

/* ============================ 静态背景 ============================ */
static void build_background(void)
{
    fill_rect(0, 0, CAR_LCD_W, CAR_LCD_H, C_BLACK);

    /* 左表：车速 */
    dial_static(DIA_L_CX, DIA_CY, SPD_MAX, 20, 40, 200.0f / 260.0f);

    /* 右表：转速 */
    dial_static(DIA_R_CX, DIA_CY, 8, 1, 1, 6.0f / 8.0f);

    /* 单位 */
    draw_text8(DIA_L_CX - 16, DIA_CY + 16, "km/h", C_WHITE2);
    draw_text8(DIA_R_CX - 40, DIA_CY + 16, "x1000 r/min", C_WHITE2);

    /* 左右竖条外框 */
    fill_rect(R_FUEL_X - 1, R_FUEL_Y - 1, R_FUEL_W + 2, 1, C_GRAY_D);
    fill_rect(R_FUEL_X - 1, R_FUEL_Y + R_FUEL_H, R_FUEL_W + 2, 1, C_GRAY_D);
    fill_rect(R_FUEL_X - 1, R_FUEL_Y - 1, 1, R_FUEL_H + 2, C_GRAY_D);
    fill_rect(R_FUEL_X + R_FUEL_W, R_FUEL_Y - 1, 1, R_FUEL_H + 2, C_GRAY_D);

    fill_rect(R_TEMP_X - 1, R_TEMP_Y - 1, R_FUEL_W + 2, 1, C_GRAY_D);
    fill_rect(R_TEMP_X - 1, R_TEMP_Y + R_FUEL_H, R_FUEL_W + 2, 1, C_GRAY_D);
    fill_rect(R_TEMP_X - 1, R_TEMP_Y - 1, 1, R_FUEL_H + 2, C_GRAY_D);
    fill_rect(R_TEMP_X + R_FUEL_W, R_TEMP_Y - 1, 1, R_FUEL_H + 2, C_GRAY_D);

    draw_char8(4, R_FUEL_Y - 16, 'F', C_GRAY);
    draw_char8(4, R_FUEL_Y + R_FUEL_H + 4, 'E', C_GRAY);
    draw_char8(R_TEMP_X + 2, R_TEMP_Y - 16, 'H', C_GRAY);
    draw_char8(R_TEMP_X + 2, R_TEMP_Y + R_FUEL_H + 4, 'C', C_GRAY);

    /* 底部分隔线 */
    fill_rect(8, 238, CAR_LCD_W - 16, 1, C_GRAY_D);

    /* 底部静态标签 */
    draw_text8(50,  R_BOT_Y, "DIST", C_GRAY);
    draw_text8(160, R_BOT_Y, "TTC",  C_GRAY);
    draw_text8(404, R_BOT_Y, "CAN",  C_GRAY);
}

/* ============================ 动态元素 ============================ */
static void draw_speed_value(uint16_t kph)
{
    dirty_add(R_VAL_L_X, R_VAL_L_Y, R_VAL_W, R_VAL_H);
    char b[4];
    if (kph > 999) kph = 999;
    b[0] = (char)('0' + (kph / 100) % 10);
    b[1] = (char)('0' + (kph / 10) % 10);
    b[2] = (char)('0' + kph % 10);
    b[3] = 0;

    restore(R_VAL_L_X, R_VAL_L_Y, R_VAL_W, R_VAL_H);
    draw_big_center(DIA_L_CX, R_VAL_L_Y + 2, b, C_WHITE);
}

static void draw_rpm_value(uint16_t rpm)
{
    dirty_add(R_VAL_R_X, R_VAL_L_Y, R_VAL_W, R_VAL_H);
    char b[4];
    if (rpm > 9999) rpm = 9999;
    b[0] = (char)('0' + (rpm / 1000) % 10);
    b[1] = '.';
    b[2] = (char)('0' + (rpm / 100) % 10);
    b[3] = 0;

    restore(R_VAL_R_X, R_VAL_L_Y, R_VAL_W, R_VAL_H);
    draw_big_center(DIA_R_CX, R_VAL_L_Y + 2, b, C_WHITE);
}

static void draw_fuel(uint8_t pct)
{
    dirty_add(R_FUEL_X, R_FUEL_Y, R_FUEL_W, R_FUEL_H);
    if (pct > 100) pct = 100;

    int h = (R_FUEL_H - 2) * pct / 100;
    uint16_t col = (pct > 25) ? C_GREEN : ((pct > 10) ? C_AMBER : C_RED);

    restore(R_FUEL_X, R_FUEL_Y, R_FUEL_W, R_FUEL_H);
    fill_rect(R_FUEL_X + 1, R_FUEL_Y + 1, R_FUEL_W - 2, R_FUEL_H - 2, C_BLACK);
    if (h > 0) fill_rect(R_FUEL_X + 1, R_FUEL_Y + R_FUEL_H - 1 - h, R_FUEL_W - 2, h, col);
}

static void draw_temp(int8_t celsius)
{
    dirty_add(R_TEMP_X, R_TEMP_Y, R_FUEL_W, R_FUEL_H);
    int pct = (int)((celsius + 40) * 100 / 165);
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    int h = (R_FUEL_H - 2) * pct / 100;
    uint16_t col = (pct > 80) ? C_RED : C_LTBLUE;

    restore(R_TEMP_X, R_TEMP_Y, R_FUEL_W, R_FUEL_H);
    fill_rect(R_TEMP_X + 1, R_TEMP_Y + 1, R_FUEL_W - 2, R_FUEL_H - 2, C_BLACK);
    if (h > 0) fill_rect(R_TEMP_X + 1, R_TEMP_Y + R_FUEL_H - 1 - h, R_FUEL_W - 2, h, col);
}

static void draw_bottom(const CarData *d)
{
    dirty_add(0, R_BOT_Y - 8, CAR_LCD_W, R_BOT_H + 16);
    char b[12];
    char *p;

    /* 挡位 */
    restore(12, R_BOT_Y, 24, R_BOT_H);
    {
        static const char gch[4] = { 'P', 'R', 'N', 'D' };
        char g = (d->gear <= 3) ? gch[d->gear] : '?';
        draw_char8(16, R_BOT_Y + 2, g, (d->gear == CAR_GEAR_R) ? C_AMBER : C_GREEN);
        draw_char8(16, R_BOT_Y + 2, g, (d->gear == CAR_GEAR_R) ? C_AMBER : C_GREEN);
    }

    /* 距离 */
    restore(94, R_BOT_Y, 60, R_BOT_H);
    if (d->obstacle_mm == 0xFFFFU || d->obstacle_mm == 0U)
    {
        draw_text8(94, R_BOT_Y + 2, "--.- m", C_GRAY);
    }
    else
    {
        p = b;
        *p++ = (char)('0' + (d->obstacle_mm / 1000) % 10);
        *p++ = '.';
        *p++ = (char)('0' + (d->obstacle_mm / 100) % 10);
        *p++ = ' ';
        *p++ = 'm';
        *p = 0;
        draw_text8(94, R_BOT_Y + 2, b, (d->obstacle_mm < 500) ? C_RED : C_WHITE);
    }

    /* TTC */
    restore(204, R_BOT_Y, 60, R_BOT_H);
    if (d->min_ttc_ms == 0xFFFFU || d->min_ttc_ms == 0U)
    {
        draw_text8(204, R_BOT_Y + 2, "--.- s", C_GRAY);
    }
    else
    {
        p = b;
        *p++ = (char)('0' + (d->min_ttc_ms / 1000) % 10);
        *p++ = '.';
        *p++ = (char)('0' + (d->min_ttc_ms / 100) % 10);
        *p++ = ' ';
        *p++ = 's';
        *p = 0;
        draw_text8(204, R_BOT_Y + 2, b, (d->min_ttc_ms < 2000) ? C_RED : C_WHITE);
    }

    /* 报警三角 */
    restore(276, R_BOT_Y - 2, 28, 26);
    {
        int cx = 290, cy = R_BOT_Y + 9;
        uint16_t col = C_GRAY;

        if (d->alarm_level == CAR_ALARM_L1)      col = C_AMBER;
        else if (d->alarm_level == CAR_ALARM_L2) col = C_RED;
        else if (d->alarm_level == CAR_ALARM_L3) col = C_RED;

        if (d->alarm_level == CAR_ALARM_NONE)
        {
            draw_text8(cx - 8, R_BOT_Y + 2, "OK", C_GREEN);
        }
        else
        {
            draw_line(cx, cy - 8, cx - 9, cy + 6, col);
            draw_line(cx, cy - 8, cx + 9, cy + 6, col);
            draw_line(cx - 9, cy + 6, cx + 9, cy + 6, col);
            draw_line(cx, cy - 3, cx, cy + 2, col);
            put_pixel(cx, cy + 4, col);
        }
    }

    /* 油量百分比 */
    restore(338, R_BOT_Y, 30, R_BOT_H);
    {
        p = b;
        if (d->fuel_pct >= 100) { *p++ = '1'; *p++ = '0'; *p++ = '0'; }
        else if (d->fuel_pct >= 10) { *p++ = (char)('0' + d->fuel_pct / 10); *p++ = (char)('0' + d->fuel_pct % 10); }
        else { *p++ = (char)('0' + d->fuel_pct); }
        *p++ = '%';
        *p = 0;
        draw_text8(340, R_BOT_Y + 2, b, C_GREEN);
    }

    /* 水温 */
    restore(370, R_BOT_Y, 30, R_BOT_H);
    {
        int c = (int)d->coolant_c;
        p = b;
        if (c < 0) { *p++ = '-'; c = -c; }
        if (c >= 100) *p++ = (char)('0' + (c / 100) % 10);
        *p++ = (char)('0' + (c / 10) % 10);
        *p++ = (char)('0' + c % 10);
        *p++ = 'C';
        *p = 0;
        draw_text8(372, R_BOT_Y + 2, b, C_LTBLUE);
    }

    /* CAN 灯 */
    restore(436, R_BOT_Y - 4, 16, 24);
    fill_rect(438, R_BOT_Y + 3, 8, 8, d->can_online ? C_GREEN : C_RED);
}

/* ============================ 场同步（轮询） ============================ */
/* 每帧调用一次：检测 VDES 下降沿（= 一帧结束），并检查 FIFO 欠载
   不阻塞、不依赖中断，任何时候都能计数 */
static void frame_poll(void)
{
    uint8_t vdes = (LTDC->CDSR & LTDC_CDSR_VDES) ? 1U : 0U;

    if ((m_vdes_last != 0U) && (vdes == 0U))
    {
        m_vsync_cnt++;              /* 进入垂直消隐 = 一帧结束 */
    }
    m_vdes_last = vdes;

    if ((LTDC->ISR & LTDC_ISR_FUIF) != 0U)
    {
        LTDC->ICR = LTDC_ICR_CFUIF;
        m_under_cnt++;
    }
}

/* 阻塞等待垂直消隐开始（VDES 变 0），此后约 3ms 内扫描不会到达内容区 */
/* 阻塞等待新一帧开始：先等进入消隐，再等消隐结束 */
static void wait_frame_start(void)
{
    uint32_t guard;

    guard = 0;
    while (((LTDC->CDSR & LTDC_CDSR_VDES) != 0U) && (guard++ < 600000U)) { }

    guard = 0;
    while (((LTDC->CDSR & LTDC_CDSR_VDES) == 0U) && (guard++ < 600000U)) { }
}

/* ============================ 公共接口 ============================ */
void CAR_Init(void)
{
    dma2d_init();

    memset(&m_data, 0, sizeof(m_data));
    m_data.gear        = CAR_GEAR_P;
    m_data.obstacle_mm = 0xFFFF;
    m_data.min_ttc_ms  = 0xFFFF;
    m_data.coolant_c   = -40;

    m_last.speed = 0xFFFFFFFFU;
    m_last.rpm   = 0xFFFFFFFFU;
    m_last.fuel  = 0xFFFFFFFFU;
    m_last.gear  = 0xFFFFFFFFU;
    m_last.alarm = 0xFFFFFFFFU;
    m_last.dist  = 0xFFFFFFFFU;
    m_last.ttc   = 0xFFFFFFFFU;
    m_last.can   = 0xFFFFFFFFU;

    m_ndl_l_old = -1;
    m_ndl_r_old = -1;

    CAR_Clear(C_BLACK);
    build_background();

    /* 静态背景存档 */
    if (m_dma2d_ok)
    {
        DMA2D->CR      = CAR_DMA2D_M2M;
        DMA2D->FGPFCCR = CAR_DMA2D_RGB565;
        DMA2D->OPFCCR  = CAR_DMA2D_RGB565;
        DMA2D->FGMAR   = (uint32_t)m_fb_a;
        DMA2D->FGOR    = 0;
        DMA2D->OMAR    = (uint32_t)m_shadow;
        DMA2D->OOR     = 0;
        DMA2D->NLR     = ((uint32_t)CAR_LCD_W << 16) | (uint32_t)CAR_LCD_H;
        DMA2D->CR     |= DMA2D_CR_START;
        dma2d_wait();
    }
    else
    {
        memcpy(m_shadow, m_fb_a, (size_t)CAR_LCD_W * CAR_LCD_H * 2);
    }

    /* 第二块缓冲填成同样背景 */
    m_front = m_fb_a;
    LTDC_Layer1->CFBAR = (uint32_t)m_fb_a;
    LTDC->SRCR = LTDC_SRCR_VBR;          /* 下一次垂直消隐时装载 */

    while ((LTDC->SRCR & LTDC_SRCR_VBR) != 0U) { }   /* 等待重载完成 */

    for (int j = 0; j < CAR_LCD_H; j++)
    {
        memcpy(m_fb_b + (uint32_t)j * CAR_LCD_W,
               m_fb_a + (uint32_t)j * CAR_LCD_W,
               (size_t)CAR_LCD_W * 2);
    }

    m_fb = m_fb_b;

    /* 场同步改为轮询，不使用 LTDC 中断 */
    m_vdes_last = (LTDC->CDSR & LTDC_CDSR_VDES) ? 1U : 0U;

    m_mode = CAR_MODE_CLUSTER;
}

void CAR_SetData(const CarData *data)
{
    if (data) m_data = *data;
}

void CAR_SetMode(CarMode mode)
{
    if (mode != m_mode)
    {
        m_last.speed = 0xFFFFFFFFU;
        m_last.rpm   = 0xFFFFFFFFU;
        m_last.fuel  = 0xFFFFFFFFU;
        m_last.gear  = 0xFFFFFFFFU;
        m_last.alarm = 0xFFFFFFFFU;
        m_last.dist  = 0xFFFFFFFFU;
        m_last.ttc   = 0xFFFFFFFFU;
        m_last.can   = 0xFFFFFFFFU;
        m_ndl_l_old  = -1;
        m_ndl_r_old  = -1;
        m_disp_speed = m_data.speed_kph;
        m_disp_rpm   = m_data.rpm;
    }
    m_mode = mode;
}

CarMode CAR_GetMode(void)
{
    return m_mode;
}

void CAR_Clear(uint16_t color565)
{
    fill_rect(0, 0, CAR_LCD_W, CAR_LCD_H, color565);
}

uint16_t *CAR_GetFrameBuffer(void)
{
    return m_fb;
}

uint32_t CAR_GetVsyncCount(void)   { return m_vsync_cnt; }
uint32_t CAR_GetUnderrunCount(void) { return m_under_cnt; }

void CAR_DebugText(int x, int y, const char *s, uint16_t color565)
{
    int len = 0;
    const char *p = s;
    while (*p++) len++;
    if (len <= 0) return;

    restore(x, y, len * 8, 16);
    draw_text8(x, y, s, color565);
}

void CAR_ShowImage(const uint16_t *src, uint16_t w, uint16_t h)
{
    int dx = (CAR_LCD_W - w) / 2;
    int dy = (CAR_LCD_H - h) / 2;
    if (dx < 0 || dy < 0) return;

    if (m_dma2d_ok)
    {
        dma2d_copy_rect(src, 0, 0, dx, dy, w, h);
    }
    else
    {
        for (int j = 0; j < h; j++)
        {
            memcpy(m_fb + (uint32_t)(dy + j) * CAR_LCD_W + dx,
                   src + (uint32_t)j * w,
                   (size_t)w * 2);
        }
    }
}

static void dirty_sync(const uint16_t *src)
{
    for (uint8_t i = 0; i < m_dn; i++)
    {
        int x = m_dx[i], y = m_dy[i], w = m_dw[i], h = m_dh[i];

        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > CAR_LCD_W) w = CAR_LCD_W - x;
        if (y + h > CAR_LCD_H) h = CAR_LCD_H - y;
        if (w <= 0 || h <= 0) continue;

        if (m_dma2d_ok) dma2d_copy_rect(src, x, y, x, y, w, h);
        else
        {
            for (int j = 0; j < h; j++)
            {
                memcpy(m_fb + (uint32_t)(y + j) * CAR_LCD_W + x,
                       src + (uint32_t)(y + j) * CAR_LCD_W + x,
                       (size_t)w * 2);
            }
        }
    }
}

void CAR_Tick(uint32_t now_ms)
{
    static uint32_t last = 0;
    uint8_t drawn = 0;

    frame_poll();

    /* 上一帧提交后，等切换真正生效，再把脏矩形同步到新后台 */
    if (m_sync_pending)
    {
        wait_frame_start();
        dirty_sync(m_front);
        m_sync_pending = 0;
    }

    dirty_reset();

    if (now_ms - last < 16) return;
    last = now_ms;

    if (m_mode != CAR_MODE_CLUSTER) return;

    if (m_data.speed_kph != m_last.speed)
    {
        draw_speed_value(m_data.speed_kph);
        m_last.speed = m_data.speed_kph;
        drawn = 1;
    }
    if (m_disp_speed != m_data.speed_kph)
    {
        m_disp_speed = (uint16_t)ease((int)m_disp_speed, (int)m_data.speed_kph, SPEED_EASE);
        update_needle(DIA_L_CX, DIA_CY, m_disp_speed, SPD_MAX,
                      &m_ndl_l_old, R_NDL_L_X, R_NDL_L_Y);

        /* 指针包围盒可能盖住表内数字，立即补画 */
        draw_speed_value(m_data.speed_kph);
        drawn = 1;
    }

    if (m_data.rpm != m_last.rpm)
    {
        draw_rpm_value(m_data.rpm);
        m_last.rpm = m_data.rpm;
        drawn = 1;
    }
    if (m_disp_rpm != m_data.rpm)
    {
        m_disp_rpm = (uint16_t)ease((int)m_disp_rpm, (int)m_data.rpm, RPM_EASE);
        update_needle(DIA_R_CX, DIA_CY, m_disp_rpm, RPM_MAX,
                      &m_ndl_r_old, R_NDL_L_X + 240, R_NDL_L_Y);

        draw_rpm_value(m_data.rpm);
        drawn = 1;
    }

    if (m_data.fuel_pct != m_last.fuel)
    {
        draw_fuel(m_data.fuel_pct);
        m_last.fuel = m_data.fuel_pct;
        drawn = 1;
    }

    if (m_data.gear != m_last.gear || m_data.alarm_level != m_last.alarm ||
        m_data.obstacle_mm != m_last.dist || m_data.min_ttc_ms != m_last.ttc ||
        m_data.can_online != m_last.can)
    {
        draw_bottom(&m_data);
        draw_temp(m_data.coolant_c);
        m_last.gear  = m_data.gear;
        m_last.alarm = m_data.alarm_level;
        m_last.dist  = m_data.obstacle_mm;
        m_last.ttc   = m_data.min_ttc_ms;
        m_last.can   = m_data.can_online;
        drawn = 1;
    }

    if (!drawn) return;

    /* 提交：下一场切到刚画好的缓冲 */
    m_front = m_fb;
    LTDC_Layer1->CFBAR = (uint32_t)m_front;
    LTDC->SRCR = LTDC_SRCR_VBR;          /* 关键：触发影子寄存器重载 */
    m_fb = (m_fb == m_fb_a) ? m_fb_b : m_fb_a;
    m_sync_pending = 1;
}



'''

code = CODE.replace("__FONT8__", font8_c).replace("__FONTBIG__", fontbig_c)
os.makedirs(OUT, exist_ok=True)
with io.open(os.path.join(OUT, "LTDC_CAR.h"), "w", encoding="utf-8") as f:
    f.write(HEADER)
with io.open(os.path.join(OUT, "LTDC_CAR.c"), "w", encoding="utf-8") as f:
    f.write(code)
print("generated", os.path.getsize(os.path.join(OUT, "LTDC_CAR.c")))
