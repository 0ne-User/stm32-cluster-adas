/**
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
