/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    can.c
  * @brief   This file provides code for the configuration
  *          of the CAN instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "can.h"

/* USER CODE BEGIN 0 */
#include "OLED.h"
/* USER CODE END 0 */

CAN_HandleTypeDef hcan;

/* CAN init function */
void MX_CAN_Init(void)
{

  /* USER CODE BEGIN CAN_Init 0 */

  /* USER CODE END CAN_Init 0 */

  /* USER CODE BEGIN CAN_Init 1 */

  /* USER CODE END CAN_Init 1 */
  hcan.Instance = CAN1;
  hcan.Init.Prescaler = 4;
  hcan.Init.Mode = CAN_MODE_NORMAL;
	//hcan.Init.Mode = CAN_MODE_LOOPBACK;
  hcan.Init.SyncJumpWidth = CAN_SJW_1TQ;
  hcan.Init.TimeSeg1 = CAN_BS1_13TQ;
  hcan.Init.TimeSeg2 = CAN_BS2_4TQ;
  hcan.Init.TimeTriggeredMode = DISABLE;
  hcan.Init.AutoBusOff = ENABLE;
  hcan.Init.AutoWakeUp = DISABLE;
  hcan.Init.AutoRetransmission = ENABLE;
  hcan.Init.ReceiveFifoLocked = DISABLE;
  hcan.Init.TransmitFifoPriority = DISABLE;
  if (HAL_CAN_Init(&hcan) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN CAN_Init 2 */

  /* USER CODE END CAN_Init 2 */

}

void HAL_CAN_MspInit(CAN_HandleTypeDef* canHandle)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};
  if(canHandle->Instance==CAN1)
  {
  /* USER CODE BEGIN CAN1_MspInit 0 */

  /* USER CODE END CAN1_MspInit 0 */
    /* CAN1 clock enable */
    __HAL_RCC_CAN1_CLK_ENABLE();

    __HAL_RCC_GPIOA_CLK_ENABLE();
    /**CAN GPIO Configuration
    PA11     ------> CAN_RX
    PA12     ------> CAN_TX
    */
    GPIO_InitStruct.Pin = GPIO_PIN_11;
    GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = GPIO_PIN_12;
    GPIO_InitStruct.Mode = GPIO_MODE_AF_PP;
    GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /* USER CODE BEGIN CAN1_MspInit 1 */

  /* USER CODE END CAN1_MspInit 1 */
  }
}

void HAL_CAN_MspDeInit(CAN_HandleTypeDef* canHandle)
{

  if(canHandle->Instance==CAN1)
  {
  /* USER CODE BEGIN CAN1_MspDeInit 0 */

  /* USER CODE END CAN1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_CAN1_CLK_DISABLE();

    /**CAN GPIO Configuration
    PA11     ------> CAN_RX
    PA12     ------> CAN_TX
    */
    HAL_GPIO_DeInit(GPIOA, GPIO_PIN_11|GPIO_PIN_12);

  /* USER CODE BEGIN CAN1_MspDeInit 1 */

  /* USER CODE END CAN1_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */
void MY_CAN_FilterTypeDef(void)
{
		OLED_ShowString(1, 1, "NORMAL");
		OLED_ShowString(2, 1, "TX: -  ");
		OLED_ShowString(3, 1, "RX: -  ");
		OLED_ShowString(4, 1, "CNT:");
		OLED_ShowNum(1, 9, HAL_RCC_GetPCLK1Freq() / 1000000, 2);
		
		CAN_FilterTypeDef CAN_Filter = {0};
		CAN_Filter.FilterBank           = 0;
		CAN_Filter.FilterMode           = CAN_FILTERMODE_IDMASK;
		CAN_Filter.FilterScale          = CAN_FILTERSCALE_32BIT;
		CAN_Filter.FilterIdHigh         = 0x0000;
		CAN_Filter.FilterIdLow          = 0x0000;
		CAN_Filter.FilterMaskIdHigh     = 0x0000;
		CAN_Filter.FilterMaskIdLow      = 0x0000;      /* 全通 */
		CAN_Filter.FilterFIFOAssignment = CAN_RX_FIFO0;
		CAN_Filter.FilterActivation     = ENABLE;
		CAN_Filter.SlaveStartFilterBank = 14;

if (HAL_CAN_ConfigFilter(&hcan, &CAN_Filter) != HAL_OK) Error_Handler();
if (HAL_CAN_Start(&hcan) != HAL_OK) Error_Handler();
}
/* USER CODE END 1 */

/* USER CODE BEGIN 2 */
static uint32_t g_tx_cnt  = 0;
static uint32_t g_rsp_cnt = 0;
static uint8_t  g_last_rsp[8];
static uint8_t  g_rsp_len = 0;

/* 发送一帧 */
static void can_send(uint32_t id, const uint8_t *d, uint8_t dlc)
{
    CAN_TxHeaderTypeDef tx;
    uint32_t mailbox;

    tx.StdId = id;
    tx.IDE   = CAN_ID_STD;
    tx.RTR   = CAN_RTR_DATA;
    tx.DLC   = dlc;

    (void)HAL_CAN_AddTxMessage(&hcan, &tx, (uint8_t *)d, &mailbox);
}

/* 显示请求 */
static void show_req(const uint8_t *f)
{
    OLED_ShowString(3, 1, "REQ");
    OLED_ShowHexNum(3, 5,  f[1], 2);
    OLED_ShowHexNum(3, 8,  f[2], 2);
    OLED_ShowHexNum(3, 11, f[3], 2);
}

/* 显示响应 */
static void show_rsp(void)
{
    if (g_rsp_len == 0)
    {
        OLED_ShowString(4, 1, "RSP  --         ");
        return;
    }

    /* 负响应 */
    if (g_last_rsp[1] == 0x7F)
    {
        OLED_ShowString(4, 1, "NRC");
        OLED_ShowHexNum(4, 5, g_last_rsp[2], 2);
        OLED_ShowHexNum(4, 8, g_last_rsp[3], 2);
        OLED_ShowString(4, 11, "     ");
        return;
    }

    /* 读故障码的正响应：59 02 09 [DTC 3B][status] */
    if (g_last_rsp[1] == 0x59)
    {
        OLED_ShowString(4, 1, "DTC");
        if (g_rsp_len >= 7)
        {
            OLED_ShowHexNum(4, 5,  g_last_rsp[4], 2);
            OLED_ShowHexNum(4, 8,  g_last_rsp[5], 2);
            OLED_ShowHexNum(4, 11, g_last_rsp[6], 2);
            OLED_ShowHexNum(4, 14, g_last_rsp[7], 2);
        }
        else
        {
            OLED_ShowString(4, 5, "NONE    ");
        }
        return;
    }

    /* 其它正响应 */
    OLED_ShowString(4, 1, "RSP");
    OLED_ShowHexNum(4, 5,  g_last_rsp[1], 2);
    OLED_ShowHexNum(4, 8,  g_last_rsp[2], 2);
    OLED_ShowHexNum(4, 11, g_last_rsp[3], 2);
    if (g_rsp_len >= 5)
    {
        OLED_ShowHexNum(4, 13, g_last_rsp[4], 2);
    }
}

void MY_CAN_DataSend(void)
{
    static uint32_t lastVeh = 0;
    static uint32_t phase   = 0;
    static uint32_t lastSec = 0xFFFFFFFFu;

    uint32_t now = HAL_GetTick();
    uint32_t sec = (now / 1000u) % 20u;      /* 20 秒一轮 */

    /* ============ 1. 整车帧：0~12 秒发送，13~19 秒停发 ============ */
    if (sec < 13u && (now - lastVeh >= 100u))
    {
        lastVeh = now;
        phase   = (phase + 1u) % 120u;

        uint32_t tri = (phase < 60u) ? (phase * 4u) : ((120u - phase) * 4u);

        uint16_t speed_x100 = (uint16_t)(2000u + tri * 50u);
        uint16_t rpm        = (uint16_t)(1500u + tri * 25u);

        uint8_t d[8];
        d[0] = (uint8_t)(speed_x100 & 0xFF);
        d[1] = (uint8_t)(speed_x100 >> 8);
        d[2] = 3;                      /* D 挡 */
        d[3] = 128;                    /* 转向 0° */
        d[4] = (uint8_t)(rpm & 0xFF);
        d[5] = (uint8_t)(rpm >> 8);
        d[6] = 68;                     /* 油量 */
        d[7] = 88 + 40;                /* 水温 */

        can_send(0x200u, d, 8);
        g_tx_cnt++;
    }

    /* ============ 2. 每秒一次的动作 ============ */
    if (sec != lastSec)
    {
        uint8_t f[8] = {0};
        uint8_t have = 0;

        lastSec = sec;

        if (sec == 15u || sec == 19u)
        {
            /* 读故障码：0x19 02 09 */
            f[0] = 0x03; f[1] = 0x19; f[2] = 0x02; f[3] = 0x09;
            have = 1;
        }
        else if (sec == 17u)
        {
            /* 清除故障码：0x14 FF FF FF */
            f[0] = 0x04; f[1] = 0x14; f[2] = 0xFF; f[3] = 0xFF; f[4] = 0xFF;
            have = 1;
        }
        else if (sec < 13u && (sec % 3u) == 0u)
        {
            /* 正常时读转速：0x22 01 02 */
            f[0] = 0x03; f[1] = 0x22; f[2] = 0x01; f[3] = 0x02;
            have = 1;
        }

        if (have)
        {
            can_send(0x7E0u, f, 8);
            show_req(f);
        }
    }

    /* ============ 3. 状态显示 ============ */
    if (sec < 13u)
    {
        OLED_ShowString(1, 1, "ECU_B  RUN ");
    }
    else
    {
        OLED_ShowString(1, 1, "ECU_B  STOP");
    }
    OLED_ShowString(2, 1, "TX:");
    OLED_ShowNum(2, 4, g_tx_cnt, 5);
    OLED_ShowString(2, 10, "R:");
    OLED_ShowNum(2, 12, g_rsp_cnt, 3);

    /* ============ 4. 接收 0x7E8 ============ */
    while (HAL_CAN_GetRxFifoFillLevel(&hcan, CAN_RX_FIFO0) > 0)
    {
        CAN_RxHeaderTypeDef rx;
        uint8_t in[8];

        if (HAL_CAN_GetRxMessage(&hcan, CAN_RX_FIFO0, &rx, in) == HAL_OK)
        {
            if (rx.StdId == 0x7E8u)
            {
                g_rsp_len = (uint8_t)(in[0] & 0x0Fu);
                for (uint8_t i = 0; i < 8; i++)
                {
                    g_last_rsp[i] = in[i];
                }
                g_rsp_cnt++;
                show_rsp();
            }
        }
    }
}
/* USER CODE END 2 */
