/**
  ******************************************************************************
  * @file    dtc.c
  * @brief   故障码管理实现
  ******************************************************************************
  * 去抖策略：连续 DTC_DEBOUNCE_TICKS 次判定失败才确认，避免抖动误报。
  ******************************************************************************
  */

#include "dtc.h"
#include <string.h>

#define DTC_MAX_ENTRIES     8
#define DTC_DEBOUNCE_TICKS  5U      /* 5 x 100ms = 500ms */

typedef struct
{
    uint32_t code;
    uint8_t  status;
    uint8_t  fail_cnt;      /* 连续失败次数 */
    uint8_t  pass_cnt;      /* 连续通过次数 */
    uint8_t  used;
} DtcEntry;

static DtcEntry s_entries[DTC_MAX_ENTRIES];
static uint32_t s_last_eval_ms;

/* ============================ 内部 ============================ */
static DtcEntry *dtc_find(uint32_t code)
{
    for (uint8_t i = 0; i < DTC_MAX_ENTRIES; i++)
    {
        if (s_entries[i].used && s_entries[i].code == code)
        {
            return &s_entries[i];
        }
    }
    return 0;
}

static DtcEntry *dtc_create(uint32_t code)
{
    for (uint8_t i = 0; i < DTC_MAX_ENTRIES; i++)
    {
        if (!s_entries[i].used)
        {
            memset(&s_entries[i], 0, sizeof(DtcEntry));
            s_entries[i].used = 1;
            s_entries[i].code = code;
            return &s_entries[i];
        }
    }
    return 0;
}

/* 一次判定：failed=1 表示本次检测到故障 */
static void dtc_evaluate(uint32_t code, uint8_t failed)
{
    DtcEntry *e = dtc_find(code);

    if (failed)
    {
        if (e == 0) e = dtc_create(code);
        if (e == 0) return;

        e->pass_cnt = 0;

        if (e->fail_cnt < 255) e->fail_cnt++;

        if (e->fail_cnt >= DTC_DEBOUNCE_TICKS)
        {
            e->status |= (DTC_STATUS_TEST_FAILED | DTC_STATUS_CONFIRMED);
        }
    }
    else
    {
        if (e == 0) return;         /* 从未报过故障，不用记录通过 */

        e->fail_cnt = 0;

        if (e->status & DTC_STATUS_TEST_FAILED)
        {
            if (e->pass_cnt < 255) e->pass_cnt++;

            if (e->pass_cnt >= DTC_DEBOUNCE_TICKS)
            {
                e->status &= (uint8_t)~DTC_STATUS_TEST_FAILED;  /* 恢复：清当前故障 */
                e->pass_cnt = 0;
                /* CONFIRMED 位保留，直到 0x14 清除 */
            }
        }
    }
}

/* ============================ 公共 ============================ */
void DTC_Init(void)
{
    memset(s_entries, 0, sizeof(s_entries));
    s_last_eval_ms = 0;
}

void DTC_Tick(uint32_t now_ms, uint8_t can_online, uint8_t sys_state)
{
    if (now_ms - s_last_eval_ms < 100U)
    {
        return;
    }
    s_last_eval_ms = now_ms;

    /* 总线丢失 */
    dtc_evaluate(DTC_CAN_BUS_LOST, (uint8_t)(can_online == 0U));

    /* 摄像头故障留给后续接入；FAULT 状态只由总线丢失产生，
       避免一次断线同时报出两个故障码 */
    (void)sys_state;

    /* 超声波：距离长时间无效视为失效（简化判定） */
    /* 这里留给后续接真实传感器，目前不判定 */
}

uint8_t DTC_ReadByStatusMask(uint8_t mask, uint32_t *codes,
                             uint8_t *status, uint8_t max_count)
{
    uint8_t n = 0;

    for (uint8_t i = 0; i < DTC_MAX_ENTRIES; i++)
    {
        if (!s_entries[i].used) continue;
        if ((s_entries[i].status & mask) == 0U) continue;
        if (n >= max_count) break;

        codes[n]  = s_entries[i].code;
        status[n] = s_entries[i].status;
        n++;
    }
    return n;
}

void DTC_ClearAll(void)
{
    memset(s_entries, 0, sizeof(s_entries));
}

uint8_t DTC_GetCount(void)
{
    uint8_t n = 0;
    for (uint8_t i = 0; i < DTC_MAX_ENTRIES; i++)
    {
        if (s_entries[i].used) n++;
    }
    return n;
}
