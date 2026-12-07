/**
  ******************************************************************************
  * @file    can_app.c
  * @brief   CAN 应用层实现
  ******************************************************************************
  * 初始化步骤编号（配合屏幕显示 I 值定位）：
  *   1  进入函数
  *   12 ConfigFilter 失败
  *   13 Start 失败（多为 RX 悬空，INAK 不消失）
  *   14 ActivateNotification 失败
  *   5  全部成功
  ******************************************************************************
  */

#include "can_app.h"
#include "can.h"
#include "app_car.h"
#include "uds.h"
#include "main.h"
#include <string.h>

static uint32_t s_tx_count;
static uint32_t s_rx_count;
#if CAN_APP_LOOPBACK_TEST
static uint32_t s_last_tx_ms;
#endif
static uint8_t  s_state       = 0xFF;
static uint8_t  s_last_tx_ret = 0xFF;
static uint8_t  s_init_step   = 0;

/* ============================ 初始化 ============================ */
void CAN_AppInit(void)
{
    CAN_FilterTypeDef f;
    s_init_step = 1;

#if CAN_APP_RX_PULLUP
    {
        /* 让 RX 在收发器未工作时保持隐性电平 */
        GPIO_InitTypeDef g;
        memset(&g, 0, sizeof(g));
        g.Pin       = GPIO_PIN_11;
        g.Mode      = GPIO_MODE_AF_PP;
        g.Pull      = GPIO_PULLUP;
        g.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
        g.Alternate = GPIO_AF9_CAN1;
        HAL_GPIO_Init(GPIOA, &g);
    }
#endif

    s_init_step = 2;

    memset(&f, 0, sizeof(f));
    f.FilterBank           = 0;
    f.FilterMode           = CAN_FILTERMODE_IDMASK;
    f.FilterScale          = CAN_FILTERSCALE_32BIT;
    f.FilterIdHigh         = 0x0000;
    f.FilterIdLow          = 0x0000;
    f.FilterMaskIdHigh     = 0x0000;    /* 全通 */
    f.FilterMaskIdLow      = 0x0000;
    f.FilterFIFOAssignment = CAN_RX_FIFO0;
    f.FilterActivation     = ENABLE;
    f.SlaveStartFilterBank = 14;

    if (HAL_CAN_ConfigFilter(&hcan1, &f) != HAL_OK)
    {
        s_init_step = 12;
        return;
    }

    s_init_step = 3;
    if (HAL_CAN_Start(&hcan1) != HAL_OK)
    {
        s_init_step = 13;
        return;
    }

    s_init_step = 4;
    if (HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING) != HAL_OK)
    {
        s_init_step = 14;
        return;
    }

    s_init_step = 5;
}

/* ============================ 发送 ============================ */
void CAN_AppSendFrame(uint32_t std_id, const uint8_t *data, uint8_t dlc)
{
    CAN_TxHeaderTypeDef hdr;
    uint32_t mailbox;
    uint8_t  buf[8];

    if (data == 0 || dlc > 8) return;

    memset(&hdr, 0, sizeof(hdr));
    hdr.StdId = std_id;
    hdr.IDE   = CAN_ID_STD;
    hdr.RTR   = CAN_RTR_DATA;
    hdr.DLC   = dlc;

    memcpy(buf, data, dlc);

    s_last_tx_ret = (uint8_t)HAL_CAN_AddTxMessage(&hcan1, &hdr, buf, &mailbox);
    if (s_last_tx_ret == (uint8_t)HAL_OK)
    {
        s_tx_count++;
    }
}


/* 环回自测：周期发送 UDS 请求，验证诊断链路 */
#if CAN_APP_UDS_SELFTEST
static void can_send_uds_demo(uint32_t now)
{
    uint8_t f[8];
    static uint8_t step = 0;

    memset(f, 0, sizeof(f));

    switch (step)
    {
        case 0:  f[0]=0x02; f[1]=0x10; f[2]=0x03; break;                       /* 进扩展会话 */
        case 1:  f[0]=0x03; f[1]=0x22; f[2]=0x01; f[3]=0x03; break;            /* 读油量 DID */
        case 2:  f[0]=0x03; f[1]=0x22; f[2]=0x01; f[3]=0x02; break;            /* 读转速 DID */
        case 3:  f[0]=0x02; f[1]=0x3E; f[2]=0x00; break;                       /* TesterPresent */
        case 4:  f[0]=0x03; f[1]=0x19; f[2]=0x02; f[3]=0x09; break;                       /* 读 DTC */
        default: f[0]=0x02; f[1]=0x10; f[2]=0x01; break;                       /* 回默认会话 */
    }
    step = (uint8_t)((step + 1U) % 6U);
    (void)now;

    CAN_AppSendFrame(0x7E0U, f, 8);
}
#endif

#if CAN_APP_LOOPBACK_TEST
static void can_send_vehicle_demo(uint32_t now)
{
    uint8_t d[8];
    uint32_t ph, tri;
    uint16_t speed_x100, rpm;

    ph  = (now / 100U) % 60U;
    tri = (ph < 30U) ? (ph * 8U) : ((60U - ph) * 8U);

    speed_x100 = (uint16_t)(2000U + tri * 50U);
    rpm        = (uint16_t)(1500U + tri * 25U);

    d[0] = (uint8_t)(speed_x100 & 0xFF);
    d[1] = (uint8_t)(speed_x100 >> 8);
    d[2] = 3;                              /* D 挡 */
    d[3] = 128;                            /* 转向 0 */
    d[4] = (uint8_t)(rpm & 0xFF);
    d[5] = (uint8_t)(rpm >> 8);
    d[6] = 42;                             /* 油量 42%，与模拟器 68% 区分 */
    d[7] = (uint8_t)(88 + 40);             /* 水温 88℃ */

    CAN_AppSendFrame(0x200U, d, 8);
}
#endif

void CAN_AppTick(uint32_t now_ms)
{
    s_state = (uint8_t)HAL_CAN_GetState(&hcan1);

#if CAN_APP_LOOPBACK_TEST
    if (s_init_step == 5U && (now_ms - s_last_tx_ms >= 100U))
    {
        s_last_tx_ms = now_ms;
        can_send_vehicle_demo(now_ms);

#if CAN_APP_UDS_SELFTEST
        {
            static uint32_t s_uds_ms = 0;
            if (now_ms - s_uds_ms >= 1000U)
            {
                s_uds_ms = now_ms;
                can_send_uds_demo(now_ms);
            }
        }
#endif
    }
#else
    (void)now_ms;
#endif
}

/* ============================ 接收回调 ============================ */
void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
    CAN_RxHeaderTypeDef hdr;
    uint8_t d[8];

    if (hcan->Instance != CAN1) return;

    memset(&hdr, 0, sizeof(hdr));

    if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &hdr, d) == HAL_OK)
    {
        s_rx_count++;

        /* 诊断帧走 UDS，其余走应用层 */
        if (hdr.StdId == UDS_REQ_ID_PHYS || hdr.StdId == UDS_REQ_ID_FUNC)
        {
            UDS_OnRequest(hdr.StdId, d, (uint8_t)hdr.DLC);
        }
        else
        {
            APP_OnCanRx(hdr.StdId, d, (uint8_t)hdr.DLC);
        }
    }
}

uint8_t  CAN_AppGetState(void)     { return s_state; }
uint8_t  CAN_AppGetLastTxRet(void) { return s_last_tx_ret; }
uint8_t  CAN_AppGetInitStep(void)  { return s_init_step; }
uint32_t CAN_AppGetTxCount(void)   { return s_tx_count; }
uint32_t CAN_AppGetRxCount(void)   { return s_rx_count; }
