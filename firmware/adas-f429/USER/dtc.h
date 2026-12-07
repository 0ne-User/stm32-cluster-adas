/**
  ******************************************************************************
  * @file    dtc.h
  * @brief   故障码（DTC）管理：判定、去抖、状态、读取、清除
  ******************************************************************************
  */
#ifndef __DTC_H
#define __DTC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* DTC 编码：3 字节，高字节为故障类别 */
#define DTC_CAMERA_FAULT      0xC10000U   /* 视觉/摄像头失效 */
#define DTC_CAN_BUS_LOST      0xC10100U   /* CAN 总线丢失 */
#define DTC_ULTRASONIC_FAULT  0xC10200U   /* 超声波传感器失效 */
#define DTC_OVER_TEMP         0xC10300U   /* 过温 */

/* 状态位（ISO 14229 DTCStatus） */
#define DTC_STATUS_TEST_FAILED        0x01U
#define DTC_STATUS_CONFIRMED          0x08U
#define DTC_STATUS_AVAILABILITY_MASK  0x09U

void    DTC_Init(void);

/* 周期调用：根据当前车辆状态判定故障（内部带去抖） */
void    DTC_Tick(uint32_t now_ms, uint8_t can_online, uint8_t sys_state);

/* 按状态掩码读取，返回实际写入的条数 */
uint8_t DTC_ReadByStatusMask(uint8_t mask, uint32_t *codes,
                             uint8_t *status, uint8_t max_count);

void    DTC_ClearAll(void);
uint8_t DTC_GetCount(void);

#ifdef __cplusplus
}
#endif
#endif /* __DTC_H */
