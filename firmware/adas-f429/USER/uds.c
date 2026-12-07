/**
  ******************************************************************************
  * @file    uds.c
  * @brief   UDS 诊断服务实现
  ******************************************************************************
  * 报文格式（单帧）：
  *   [PCI] [SID] [参数...]            PCI 高半字节 0，低半字节 = 长度
  * 正响应：[PCI] [SID+0x40] [参数...]
  * 负响应：[03]  [0x7F] [SID] [NRC]
  ******************************************************************************
  */

#include "uds.h"
#include "can_app.h"
#include "app_car.h"
#include "dtc.h"
#include <string.h>

/* 服务号 */
#define SID_SESSION_CTRL      0x10U
#define SID_ECU_RESET         0x11U
#define SID_CLEAR_DTC         0x14U
#define SID_READ_DTC          0x19U
#define SID_READ_DID          0x22U
#define SID_WRITE_DID         0x2EU
#define SID_TESTER_PRESENT    0x3EU

/* 负响应码 */
#define NRC_SERVICE_NOT_SUPPORTED   0x11U
#define NRC_SUBFUNC_NOT_SUPPORTED   0x12U
#define NRC_INCORRECT_LENGTH        0x13U
#define NRC_CONDITIONS_NOT_CORRECT  0x22U
#define NRC_REQUEST_OUT_OF_RANGE    0x31U
#define NRC_RESPONSE_PENDING        0x78U

/* DID */
#define DID_VIN               0xF190U
#define DID_PART_NUMBER       0xF187U
#define DID_SERIAL_NUMBER     0xF18CU
#define DID_SPEED             0x0101U
#define DID_RPM               0x0102U
#define DID_FUEL              0x0103U
#define DID_GEAR              0x0104U
#define DID_OBSTACLE          0x0105U
#define DID_ALARM             0x0106U
#define DID_TTC               0x0107U
#define DID_COOLANT           0x0108U

static uint8_t  s_session = UDS_SESSION_DEFAULT;
static uint32_t s_session_ms;
static uint32_t s_req_count;
static uint32_t s_resp_count;
static uint8_t  s_last_nrc;

/* ============================ 发送 ============================ */
static void uds_send(const uint8_t *payload, uint8_t len)
{
    uint8_t frame[8];

    if (len > 7U) return;              /* 单帧最多 7 字节 */

    memset(frame, 0, sizeof(frame));
    frame[0] = (uint8_t)(len & 0x0FU); /* SF，长度 */
    memcpy(&frame[1], payload, len);

    CAN_AppSendFrame(UDS_RESP_ID, frame, 8);
    s_resp_count++;
}

static void uds_negative(uint8_t sid, uint8_t nrc)
{
    uint8_t p[3];
    p[0] = 0x7FU;
    p[1] = sid;
    p[2] = nrc;
    s_last_nrc = nrc;
    uds_send(p, 3);
}

static void uds_positive(uint8_t sid, const uint8_t *data, uint8_t len)
{
    uint8_t p[8];
    if (len > 6U) len = 6U;
    p[0] = (uint8_t)(sid + 0x40U);
    if (len) memcpy(&p[1], data, len);
    uds_send(p, (uint8_t)(len + 1U));
}

/* ============================ 0x10 会话控制 ============================ */
static void svc_session(uint8_t sub, uint8_t dlc)
{
    uint8_t resp[4];

    if (dlc < 1U) { uds_negative(SID_SESSION_CTRL, NRC_INCORRECT_LENGTH); return; }

    switch (sub & 0x7FU)
    {
        case UDS_SESSION_DEFAULT:
        case UDS_SESSION_PROGRAM:
        case UDS_SESSION_EXTENDED:
            s_session    = (uint8_t)(sub & 0x7FU);
            s_session_ms = 0;          /* 由 Tick 记录时间 */
            resp[0] = s_session;
            resp[1] = 0x00U;           /* P2 = 50ms 高字节 */
            resp[2] = 0x32U;
            resp[3] = 0x01U;           /* P2* = 5000ms 简化表示 */
            uds_positive(SID_SESSION_CTRL, resp, 4);
            break;

        default:
            uds_negative(SID_SESSION_CTRL, NRC_SUBFUNC_NOT_SUPPORTED);
            break;
    }
}

/* ============================ 0x22 读 DID ============================ */
static void svc_read_did(const uint8_t *d, uint8_t dlc)
{
    uint16_t did;
    uint8_t  buf[8];
    CarData  car;

    if (dlc < 2U) { uds_negative(SID_READ_DID, NRC_INCORRECT_LENGTH); return; }

    did = (uint16_t)(((uint16_t)d[0] << 8) | d[1]);
    APP_GetDisplayData(&car);

    buf[0] = d[0];
    buf[1] = d[1];

    switch (did)
    {
        case DID_VIN:
        {
            /* 17 字节 VIN 超出单帧，这里用短标识代替（后续实现多帧） */
            const char *vin = "LSVAA0000ADAS0001";
            memcpy(&buf[2], vin, 4);           /* 只回前 4 字节，示意 */
            uds_positive(SID_READ_DID, buf, 6);
            break;
        }

        case DID_PART_NUMBER:
            buf[2] = 'A'; buf[3] = 'D'; buf[4] = 'A'; buf[5] = 'S';
            uds_positive(SID_READ_DID, buf, 6);
            break;

        case DID_SERIAL_NUMBER:
            buf[2] = 0x00; buf[3] = 0x00; buf[4] = 0x00; buf[5] = 0x01;
            uds_positive(SID_READ_DID, buf, 6);
            break;

        case DID_SPEED:                    /* 0.1 km/h */
            buf[2] = (uint8_t)((car.speed_kph * 10U) >> 8);
            buf[3] = (uint8_t)((car.speed_kph * 10U) & 0xFFU);
            uds_positive(SID_READ_DID, buf, 4);
            break;

        case DID_RPM:
            buf[2] = (uint8_t)(car.rpm >> 8);
            buf[3] = (uint8_t)(car.rpm & 0xFFU);
            uds_positive(SID_READ_DID, buf, 4);
            break;

        case DID_FUEL:
            buf[2] = car.fuel_pct;
            uds_positive(SID_READ_DID, buf, 3);
            break;

        case DID_GEAR:
            buf[2] = car.gear;
            uds_positive(SID_READ_DID, buf, 3);
            break;

        case DID_OBSTACLE:
            buf[2] = (uint8_t)(car.obstacle_mm >> 8);
            buf[3] = (uint8_t)(car.obstacle_mm & 0xFFU);
            uds_positive(SID_READ_DID, buf, 4);
            break;

        case DID_ALARM:
            buf[2] = car.alarm_level;
            uds_positive(SID_READ_DID, buf, 3);
            break;

        case DID_TTC:
            buf[2] = (uint8_t)(car.min_ttc_ms >> 8);
            buf[3] = (uint8_t)(car.min_ttc_ms & 0xFFU);
            uds_positive(SID_READ_DID, buf, 4);
            break;

        case DID_COOLANT:
            buf[2] = (uint8_t)car.coolant_c;
            uds_positive(SID_READ_DID, buf, 3);
            break;

        default:
            uds_negative(SID_READ_DID, NRC_REQUEST_OUT_OF_RANGE);
            break;
    }
}

/* ============================ 0x19 读 DTC ============================ */
static void svc_read_dtc(const uint8_t *d, uint8_t dlc)
{
    uint8_t  buf[8];
    uint32_t codes[2];
    uint8_t  stat[2];
    uint8_t  n;
    uint8_t  mask;

    if (dlc < 2U) { uds_negative(SID_READ_DTC, NRC_INCORRECT_LENGTH); return; }
    if (d[0] != 0x02U) { uds_negative(SID_READ_DTC, NRC_SUBFUNC_NOT_SUPPORTED); return; }

    mask = d[1];
    n = DTC_ReadByStatusMask(mask, codes, stat, 2);

    /* 59 02 <可用状态掩码> [DTC1(3B) status] [DTC2(3B) status] ... */
    buf[0] = 0x02U;
    buf[1] = DTC_STATUS_AVAILABILITY_MASK;

    if (n == 0U)
    {
        uds_positive(SID_READ_DTC, buf, 2);
        return;
    }

    /* 单帧最多容纳 1 个 DTC：3B 编码 + 1B 状态 */
    buf[2] = (uint8_t)(codes[0] >> 16);
    buf[3] = (uint8_t)(codes[0] >> 8);
    buf[4] = (uint8_t)(codes[0] & 0xFFU);
    buf[5] = stat[0];

    uds_positive(SID_READ_DTC, buf, 6);
}

/* ============================ 0x14 清除 DTC ============================ */
static void svc_clear_dtc(const uint8_t *d, uint8_t dlc)
{
    if (dlc < 3U) { uds_negative(SID_CLEAR_DTC, NRC_INCORRECT_LENGTH); return; }

    /* 组 0xFFFFFF = 全部 DTC */
    if (d[0] == 0xFFU && d[1] == 0xFFU && d[2] == 0xFFU)
    {
        DTC_ClearAll();
        uds_positive(SID_CLEAR_DTC, 0, 0);
    }
    else
    {
        uds_negative(SID_CLEAR_DTC, NRC_REQUEST_OUT_OF_RANGE);
    }
}

/* ============================ 0x3E TesterPresent ============================ */
static void svc_tester_present(uint8_t sub)
{
    uint8_t r[1];

    s_session_ms = 0;                  /* 刷新会话计时 */

    if (sub & 0x80U)
    {
        return;                        /* 抑制正响应 */
    }

    r[0] = (uint8_t)(sub & 0x7FU);
    uds_positive(SID_TESTER_PRESENT, r, 1);
}

/* ============================ 分发 ============================ */
void UDS_OnRequest(uint32_t can_id, const uint8_t *data, uint8_t dlc)
{
    uint8_t  pci, len;
    uint8_t  sid;
    const uint8_t *p;
    uint8_t  plen;

    if (data == 0 || dlc < 2U) return;
    if (can_id != UDS_REQ_ID_PHYS && can_id != UDS_REQ_ID_FUNC) return;

    pci = data[0];

    /* 只处理单帧 */
    if ((pci & 0xF0U) != 0x00U) return;

    len = (uint8_t)(pci & 0x0FU);
    if (len == 0U || len > 7U || (uint8_t)(dlc - 1U) < len) return;

    sid  = data[1];
    p    = &data[2];
    plen = (uint8_t)(len - 1U);

    s_req_count++;

    switch (sid)
    {
        case SID_SESSION_CTRL:
            svc_session(plen ? p[0] : 0xFFU, plen);
            break;

        case SID_READ_DID:
            svc_read_did(p, plen);
            break;

        case SID_READ_DTC:
            svc_read_dtc(p, plen);
            break;

        case SID_CLEAR_DTC:
            svc_clear_dtc(p, plen);
            break;

        case SID_TESTER_PRESENT:
            svc_tester_present(plen ? p[0] : 0x00U);
            break;

        case SID_ECU_RESET:
            uds_negative(SID_ECU_RESET, NRC_SERVICE_NOT_SUPPORTED);
            break;

        case SID_WRITE_DID:
            uds_negative(SID_WRITE_DID, NRC_SERVICE_NOT_SUPPORTED);
            break;

        default:
            uds_negative(sid, NRC_SERVICE_NOT_SUPPORTED);
            break;
    }
}

/* ============================ 周期处理 ============================ */
void UDS_Tick(uint32_t now_ms)
{
    CarData car;

    APP_GetDisplayData(&car);
    DTC_Tick(now_ms, car.can_online, car.sys_state);

    /* S3 会话超时 */
    if (s_session_ms == 0U)
    {
        s_session_ms = now_ms ? now_ms : 1U;
    }
    else if ((now_ms - s_session_ms) > UDS_S3_TIMEOUT_MS)
    {
        s_session = UDS_SESSION_DEFAULT;
        s_session_ms = now_ms;
    }
}

void UDS_Init(void)
{
    s_session    = UDS_SESSION_DEFAULT;
    s_session_ms = 0;
    s_req_count  = 0;
    s_resp_count = 0;
    s_last_nrc   = 0;
    DTC_Init();
}

uint8_t  UDS_GetSession(void)        { return s_session; }
uint32_t UDS_GetRequestCount(void)   { return s_req_count; }
uint32_t UDS_GetResponseCount(void)  { return s_resp_count; }
uint8_t  UDS_GetLastNrc(void)        { return s_last_nrc; }
