/**
  ******************************************************************************
  * @file    can_app.h
  * @brief   CAN 应用层：过滤器、接收回调、环回自测、诊断信息
  ******************************************************************************
  */
#ifndef __CAN_APP_H
#define __CAN_APP_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* 1 = 环回自测：周期发送 0x200（无需外部硬件） */
#define CAN_APP_LOOPBACK_TEST   0

/* 1 = 把 CAN_RX(PA11) 配成上拉。PA11/PA12 与 USB 复用，
       收发器未选中时 RX 悬空会导致 HAL_CAN_Start 超时 */
#define CAN_APP_RX_PULLUP       0

/* 1 = 环回模式下自动发 UDS 请求，验证诊断链路 */
#define CAN_APP_UDS_SELFTEST    0

void     CAN_AppInit(void);
void     CAN_AppTick(uint32_t now_ms);
void     CAN_AppSendFrame(uint32_t std_id, const uint8_t *data, uint8_t dlc);

uint32_t CAN_AppGetTxCount(void);
uint32_t CAN_AppGetRxCount(void);
uint8_t  CAN_AppGetState(void);        /* HAL_CAN_GetState 快照 */
uint8_t  CAN_AppGetLastTxRet(void);    /* 最近一次 AddTxMessage 返回值 */
uint8_t  CAN_AppGetInitStep(void);     /* 初始化走到哪一步，5 = 全部成功 */

#ifdef __cplusplus
}
#endif
#endif /* __CAN_APP_H */
