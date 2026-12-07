/**
  ******************************************************************************
  * @file    app_car.h
  * @brief   裸机应用框架：状态机 + 软定时 + 数据层 + 超时降级
  ******************************************************************************
  * 设计要点：
  *   1. 主循环只调 APP_Tick()，所有周期任务由内部软定时调度。
  *   2. 数据源抽象：模拟器 / CAN，二者填同一份 CarSignals，UI 不感知。
  *   3. 状态机：SELFTEST → NORMAL ⇄ RVC，NORMAL → FAULT（总线丢失）。
  ******************************************************************************
  */
#ifndef __APP_CAR_H
#define __APP_CAR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "LTDC_CAR.h"

/* ------------------------- 应用状态 ------------------------- */
typedef enum
{
    APP_STATE_SELFTEST = 0,   /* 上电自检：全部指示灯亮 */
    APP_STATE_NORMAL,         /* 正常显示仪表 */
    APP_STATE_RVC,            /* 倒车影像 */
    APP_STATE_FAULT           /* 总线故障降级 */
} AppState;

/* 是否启用倒车切换（没有摄像头时设 0，避免切过去黑屏） */
#define APP_ENABLE_RVC      0

/* CAN 报文 ID（与通信矩阵 v1.1 一致） */
#define CAN_ID_ADAS_STATUS  0x100U
#define CAN_ID_OBSTACLE     0x101U
#define CAN_ID_TARGET       0x102U
#define CAN_ID_VEHICLE      0x200U
#define CAN_ID_TB_STATUS    0x300U
#define CAN_ID_NM           0x400U

/* 超时阈值 */
#define APP_CAN_TIMEOUT_MS   500U    /* 500ms 没收到 0x200 → 总线离线 */
#define APP_FAULT_DELAY_MS   3000U   /* 离线持续 3s → 进入 FAULT */
#define APP_SELFTEST_MS      1200U   /* 自检时长 */

/* ------------------------- API ------------------------- */
void     APP_Init(void);                      /* 在 CAR_Init() 之后调用一次 */
void     APP_Tick(uint32_t now_ms);           /* 主循环里反复调用 */
AppState APP_GetState(void);
const char *APP_GetStateName(void);

/* 数据源切换：1 = 内部模拟器（默认），0 = 使用 CAN 数据 */
void APP_UseSimulator(uint8_t on);

/* CAN 接收回调：在 CAN 收帧后调用（中断里只做入队，解析在这里） */
void APP_OnCanRx(uint32_t id, const uint8_t *data, uint8_t dlc);

/* 读取当前显示数据（供 UDS 诊断读取） */
void APP_GetDisplayData(CarData *out);

/* 看门狗：默认空实现，用户在 app_car.c 里填 HAL_IWDG_Refresh */
void APP_FeedWatchdog(void);


#ifdef __cplusplus
}
#endif
#endif /* __APP_CAR_H */
