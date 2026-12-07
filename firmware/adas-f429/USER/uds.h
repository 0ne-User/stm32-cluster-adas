/**
  ******************************************************************************
  * @file    uds.h
  * @brief   UDS 诊断服务（ISO 14229 子集）
  ******************************************************************************
  * 支持：0x10 / 0x22 / 0x19 / 0x14 / 0x3E
  * 寻址：0x7E0 物理请求、0x7DF 功能请求、0x7E8 响应
  * 限制：只支持单帧（ISO-TP 多帧未实现）
  ******************************************************************************
  */
#ifndef __UDS_H
#define __UDS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define UDS_REQ_ID_PHYS       0x7E0U
#define UDS_REQ_ID_FUNC       0x7DFU
#define UDS_RESP_ID           0x7E8U

#define UDS_SESSION_DEFAULT   0x01U
#define UDS_SESSION_PROGRAM   0x02U
#define UDS_SESSION_EXTENDED  0x03U

#define UDS_S3_TIMEOUT_MS     5000U   /* 5s 无 TesterPresent 回默认会话 */

void     UDS_Init(void);
void     UDS_OnRequest(uint32_t can_id, const uint8_t *data, uint8_t dlc);
void     UDS_Tick(uint32_t now_ms);

uint8_t  UDS_GetSession(void);
uint32_t UDS_GetRequestCount(void);
uint32_t UDS_GetResponseCount(void);
uint8_t  UDS_GetLastNrc(void);

#ifdef __cplusplus
}
#endif
#endif /* __UDS_H */
