/**
  ******************************************************************************
  * @file    app_car.c
  * @brief   裸机应用框架实现
  ******************************************************************************
  */

#include "app_car.h"
#include "LTDC_CAR.h"
#include <string.h>

/* ============================ 内部状态 ============================ */
typedef struct
{
    AppState state;
    uint32_t state_enter_ms;

    /* 软定时器 */
    uint32_t t33, t100, t500;

    /* 车辆信号（来自 CAN 或模拟器） */
    uint16_t speed_x100;      /* 0.01 km/h */
    uint16_t rpm;
    uint8_t  fuel_pct;
    uint8_t  gear;
    int8_t   coolant_c;
    int16_t  steer_x2;

    /* ADAS */
    uint8_t  alarm_level;
    uint8_t  sys_state;
    uint16_t obstacle_mm;
    uint8_t  confidence;
    uint16_t ttc_ms;
    uint8_t  target_count;
    uint8_t  target_type;

    /* 总线状态 */
    uint8_t  can_online;
    uint32_t last_vehicle_ms;   /* 最后一次收到 0x200 的时刻 */
    uint32_t offline_since_ms;  /* 开始离线的时刻 */
    uint8_t  offline_started;
    uint8_t  rx_flag;          /* CAN 收到 0x200 的标记，由 16ms 任务消费 */

    /* 模拟器 */
    uint8_t  use_sim;
    uint32_t sim_phase;
} AppCtx;

static AppCtx s_ctx;

/* ============================ 工具 ============================ */
static uint16_t rd_u16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }

const char *APP_GetStateName(void)
{
    switch (s_ctx.state)
    {
        case APP_STATE_SELFTEST: return "SELFTEST";
        case APP_STATE_NORMAL:   return "NORMAL";
        case APP_STATE_RVC:      return "RVC";
        case APP_STATE_FAULT:    return "FAULT";
        default:                 return "?";
    }
}

AppState APP_GetState(void) { return s_ctx.state; }

void APP_UseSimulator(uint8_t on) { s_ctx.use_sim = (uint8_t)(on ? 1 : 0); }

/* ============================ 状态切换 ============================ */
static void app_enter(AppState st, uint32_t now)
{
    s_ctx.state = st;
    s_ctx.state_enter_ms = now;

    switch (st)
    {
        case APP_STATE_SELFTEST:
            break;

        case APP_STATE_NORMAL:
#if APP_ENABLE_RVC
            CAR_SetMode(CAR_MODE_CLUSTER);
#endif
            break;

        case APP_STATE_RVC:
#if APP_ENABLE_RVC
            CAR_SetMode(CAR_MODE_RVC);
#endif
            break;

        case APP_STATE_FAULT:
            break;

        default:
            break;
    }
}

/* ============================ CAN 解析 ============================ */
void APP_OnCanRx(uint32_t id, const uint8_t *data, uint8_t dlc)
{
    if (data == 0 || dlc < 2) return;

    switch (id)
    {
        case CAN_ID_VEHICLE:            /* 0x200 整车状态 */
            if (dlc < 8) break;
            s_ctx.speed_x100  = rd_u16(&data[0]);
            s_ctx.gear        = data[2];
            s_ctx.steer_x2    = (int16_t)data[3] - 128;  /* 物理值 = raw*0.5-64，这里按 0.5° 存：raw-128 */
            s_ctx.rpm         = rd_u16(&data[4]);
            s_ctx.fuel_pct    = data[6];
            s_ctx.coolant_c   = (int8_t)((int16_t)data[7] - 40);

            s_ctx.rx_flag = 1;             /* 时间戳在 app_task_16ms 里更新 */
            break;

        case CAN_ID_ADAS_STATUS:        /* 0x100 */
            if (dlc < 4) break;
            s_ctx.alarm_level = data[0];
            s_ctx.sys_state   = data[1];
            s_ctx.obstacle_mm = rd_u16(&data[2]);
            if (dlc >= 5) s_ctx.confidence = data[4];
            break;

        case CAN_ID_OBSTACLE:           /* 0x101 超声波距离通常更近 */
            if (dlc < 2) break;
            {
                uint16_t d = rd_u16(&data[0]);
                if (d != 0xFFFF && d != 0 && d < s_ctx.obstacle_mm)
                {
                    s_ctx.obstacle_mm = d;
                }
            }
            break;

        case CAN_ID_TARGET:             /* 0x102 */
            if (dlc < 3) break;
            s_ctx.target_count = data[0];
            s_ctx.ttc_ms       = rd_u16(&data[1]);
            if (dlc >= 4) s_ctx.target_type = data[3];
            break;

        default:
            break;
    }
}

/* ============================ 模拟器 ============================ */
static void app_run_simulator(uint32_t now)
{
    s_ctx.sim_phase = (now / 20U) % 240U;
    uint32_t tri = (s_ctx.sim_phase < 120U) ? (s_ctx.sim_phase * 2U)
                                            : ((240U - s_ctx.sim_phase) * 2U);

    s_ctx.speed_x100  = (uint16_t)(2000U + tri * 50U);      /* 20.00 ~ 140.00 km/h */
    s_ctx.rpm         = (uint16_t)(1500U + tri * 25U);      /* 1500 ~ 7500 */
    s_ctx.fuel_pct    = 68;
    s_ctx.gear        = CAR_GEAR_D;
    s_ctx.coolant_c   = 88;
    s_ctx.alarm_level = (s_ctx.speed_x100 > 11000U) ? CAR_ALARM_L1 : CAR_ALARM_NONE;
    s_ctx.obstacle_mm = 1200;
    s_ctx.ttc_ms      = 2100;
    s_ctx.can_online  = 1;
    s_ctx.offline_started = 0;
    s_ctx.last_vehicle_ms = now;
}

/* ============================ 周期任务 ============================ */
static void app_task_100ms(uint32_t now)
{
    if (s_ctx.use_sim)
    {
        app_run_simulator(now);
    }
}

static void app_task_16ms(uint32_t now)
{
    CarData d;

    /* 收到过 0x200 → 更新时间戳、置在线 */
    if (s_ctx.rx_flag)
    {
        s_ctx.rx_flag        = 0;
        s_ctx.can_online     = 1;
        s_ctx.offline_started = 0;
        s_ctx.last_vehicle_ms = now;
    }

    memset(&d, 0, sizeof(d));

    if (s_ctx.state == APP_STATE_SELFTEST)
    {
        /* 自检：全部点亮，验证每个元素都能显示 */
        d.speed_kph   = 188;
        d.rpm         = 8000;
        d.fuel_pct    = 100;
        d.gear        = CAR_GEAR_D;
        d.alarm_level = CAR_ALARM_L3;
        d.sys_state   = 0;
        d.obstacle_mm = 300;
        d.min_ttc_ms  = 800;
        d.can_online  = 1;
    }
    else if (s_ctx.state == APP_STATE_FAULT)
    {
        /* 降级：指针归零，数据位显示无效值 */
        d.speed_kph   = 0;
        d.rpm         = 0;
        d.fuel_pct    = 0;
        d.gear        = CAR_GEAR_N;
        d.alarm_level = CAR_ALARM_L2;
        d.sys_state   = 3;
        d.obstacle_mm = 0xFFFF;
        d.min_ttc_ms  = 0xFFFF;
        d.can_online  = 0;
    }
    else
    {
        d.speed_kph   = (uint16_t)(s_ctx.speed_x100 / 100U);
        d.rpm         = s_ctx.rpm;
        d.fuel_pct    = s_ctx.fuel_pct;
        d.gear        = s_ctx.gear;
        d.coolant_c   = s_ctx.coolant_c;
        d.alarm_level = s_ctx.alarm_level;
        d.sys_state   = s_ctx.sys_state;
        d.obstacle_mm = s_ctx.obstacle_mm;
        d.min_ttc_ms  = s_ctx.ttc_ms;
        d.can_online  = s_ctx.can_online;
    }

    CAR_SetData(&d);
    CAR_Tick(now);
}

static void app_task_500ms(uint32_t now)
{
    /* 总线超时检测 */
    if (!s_ctx.use_sim)
    {
        if (s_ctx.can_online && (now - s_ctx.last_vehicle_ms > APP_CAN_TIMEOUT_MS))
        {
            s_ctx.can_online = 0;
            s_ctx.offline_since_ms = now;
            s_ctx.offline_started = 1;
        }
    }

    /* 看门狗 */
    APP_FeedWatchdog();
}

/* ============================ 状态机 ============================ */
static void app_update_state(uint32_t now)
{
    switch (s_ctx.state)
    {
        case APP_STATE_SELFTEST:
            if (now - s_ctx.state_enter_ms >= APP_SELFTEST_MS)
            {
                app_enter(APP_STATE_NORMAL, now);
            }
            break;

        case APP_STATE_NORMAL:
            if (!s_ctx.can_online && s_ctx.offline_started &&
                (now - s_ctx.offline_since_ms > APP_FAULT_DELAY_MS))
            {
                app_enter(APP_STATE_FAULT, now);
            }
#if APP_ENABLE_RVC
            else if (s_ctx.gear == CAR_GEAR_R)
            {
                app_enter(APP_STATE_RVC, now);
            }
#endif
            break;

        case APP_STATE_RVC:
            if (s_ctx.gear != CAR_GEAR_R)
            {
                app_enter(APP_STATE_NORMAL, now);
            }
            break;

        case APP_STATE_FAULT:
            if (s_ctx.can_online)
            {
                app_enter(APP_STATE_NORMAL, now);
            }
            break;

        default:
            app_enter(APP_STATE_NORMAL, now);
            break;
    }
}

/* ============================ 公共接口 ============================ */
void APP_Init(void)
{
    memset(&s_ctx, 0, sizeof(s_ctx));

    s_ctx.state       = APP_STATE_SELFTEST;
    s_ctx.use_sim     = 1;
    s_ctx.gear        = CAR_GEAR_P;
    s_ctx.obstacle_mm = 0xFFFF;
    s_ctx.ttc_ms      = 0xFFFF;
    s_ctx.fuel_pct    = 0;

    APP_FeedWatchdog();
}

void APP_Tick(uint32_t now_ms)
{
    if (now_ms - s_ctx.t33 >= 16U)
    {
        s_ctx.t33 = now_ms;
        app_task_16ms(now_ms);
    }

    if (now_ms - s_ctx.t100 >= 100U)
    {
        s_ctx.t100 = now_ms;
        app_task_100ms(now_ms);
    }

    if (now_ms - s_ctx.t500 >= 500U)
    {
        s_ctx.t500 = now_ms;
        app_task_500ms(now_ms);
    }

    app_update_state(now_ms);
}

void APP_GetDisplayData(CarData *out)
{
    if (out == 0) return;
    memset(out, 0, sizeof(CarData));
    out->speed_kph   = (uint16_t)(s_ctx.speed_x100 / 100U);
    out->rpm         = s_ctx.rpm;
    out->fuel_pct    = s_ctx.fuel_pct;
    out->gear        = s_ctx.gear;
    out->coolant_c   = s_ctx.coolant_c;
    out->alarm_level = s_ctx.alarm_level;
    out->sys_state   = s_ctx.sys_state;
    out->obstacle_mm = s_ctx.obstacle_mm;
    out->min_ttc_ms  = s_ctx.ttc_ms;
    out->can_online  = s_ctx.can_online;
}

/* 默认空实现；用户在这里填 HAL_IWDG_Refresh(&hiwdg); */
__attribute__((weak)) void APP_FeedWatchdog(void)
{
}
