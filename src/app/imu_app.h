/**
 * @file    imu_app.h
 * @brief   台架 IMU 应用层：冲击检测 + 车辆移动判断
 *
 * 冲击：合矢量 |a| 超过阈值，报一次事件；回落到释放阈值以下结束。
 *
 * 车辆：500ms 窗口，对去重力后的加速度做两次积分得到位移。
 *   晃动/敲桌子：加速度来回抵消，窗口位移小 -> 仍判静止；
 *   拿着设备前后左右上下直线移动：位移累积 -> 判车辆开启。
 * 这是按需求做的“速度积分”判据，不是振动 RMS。
 */
#ifndef __IMU_APP_H__
#define __IMU_APP_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

/* 冲击事件：|a| 含重力，静止约 1000mg */
#ifndef RD91_IMPACT_ENTER_MG
#define RD91_IMPACT_ENTER_MG     2000U
#endif
#ifndef RD91_IMPACT_RELEASE_MG
#define RD91_IMPACT_RELEASE_MG   1500U
#endif
#ifndef RD91_IMPACT_GAP_MS
#define RD91_IMPACT_GAP_MS       150U
#endif
#ifndef RD91_IMPACT_MAX_MS
#define RD91_IMPACT_MAX_MS       2000U
#endif
/* 只有持续时间不超过这个值的才上报为冲击；更长的是手持移动 */
#ifndef RD91_IMPACT_REPORT_MAX_MS
#define RD91_IMPACT_REPORT_MAX_MS 400U
#endif

/* 入侵判定：布防且未鉴权时，WINDOW 内累计 COUNT 次冲击 -> 入侵。
 * 行业常见做法：单次冲击可能只是磕碰，短时间连续冲击才判入侵。 */
#ifndef RD91_INTRUSION_WINDOW_MS
#define RD91_INTRUSION_WINDOW_MS 10000U
#endif
#ifndef RD91_INTRUSION_COUNT
#define RD91_INTRUSION_COUNT     3U
#endif

/* DRDY 之后等 1ms 再读，避开芯片内部更新窗口；
 * 这个周期只是 DRDY 丢失时的兜底间隔。 */
#ifndef RD91_IMU_APP_PERIOD_MS
#define RD91_IMU_APP_PERIOD_MS   10U
#endif
#ifndef RD91_IMU_APP_DRDY_DELAY_MS
#define RD91_IMU_APP_DRDY_DELAY_MS 1U
#endif
/* 1 = DRDY 触发读取；0 = 只用上面的定时周期读取 */
#ifndef RD91_IMU_APP_USE_DRDY
#define RD91_IMU_APP_USE_DRDY    0
#endif

/* 车辆位移窗口：至少 500ms 的速度积分，取 1 秒让手持移动更稳 */
#ifndef RD91_VEH_WINDOW_MS
#define RD91_VEH_WINDOW_MS       1000U
#endif
/* 窗口合位移门限（mm）：晃动一般 <40mm，直线移动通常 >60mm */
#ifndef RD91_VEH_ENTER_MM
#define RD91_VEH_ENTER_MM        250U
#endif
#ifndef RD91_VEH_EXIT_MM
#define RD91_VEH_EXIT_MM         150U
#endif
#ifndef RD91_VEH_ENTER_WINDOWS
#define RD91_VEH_ENTER_WINDOWS   2U
#endif
#ifndef RD91_VEH_EXIT_WINDOWS
#define RD91_VEH_EXIT_WINDOWS    2U
#endif
#ifndef RD91_VEH_MIN_SAMPLES
#define RD91_VEH_MIN_SAMPLES     30U
#endif
/* 重力低通：g += (a-g)/DIV，100Hz 下 512 约 5 秒时间常数 */
#ifndef RD91_VEH_GRAVITY_DIV
#define RD91_VEH_GRAVITY_DIV     512U
#endif
/* 陀螺仪：±2048dps 量程下 16 LSB/(deg/s) */
#ifndef RD91_GYRO_LSB_PER_DPS
#define RD91_GYRO_LSB_PER_DPS    16.0f
#endif
/* 互补滤波修正增益（1/s）：越大越信加速度计，越小越信陀螺 */
#ifndef RD91_GYRO_COMP_K
#define RD91_GYRO_COMP_K         0.2f
#endif
/* 上电静止校准陀螺零偏的样本数（10ms 一个，100 个约 1 秒） */
#ifndef RD91_GYRO_CAL_SAMPLES
#define RD91_GYRO_CAL_SAMPLES    100U
#endif
/* 积分前对去重力残差限幅，防止敲击脉冲把速度积分灌飞 */
#ifndef RD91_VEH_ACC_CLAMP_MG
#define RD91_VEH_ACC_CLAMP_MG    300
#endif
/* 窗口 AC RMS 低于此值视为静止，速度清零（ZUPT） */
#ifndef RD91_VEH_STILL_RMS_MG
#define RD91_VEH_STILL_RMS_MG    20U
#endif
/* 进入 MOVING 还要求窗口 RMS 达到这个值，滤掉桌面轻微振动 */
#ifndef RD91_VEH_ENTER_RMS_MG
#define RD91_VEH_ENTER_RMS_MG    120U
#endif
/* 逐样本零速更新：|a| 接近 1g 且三轴角速度都很小 */
#ifndef RD91_ZUPT_ACC_MG
#define RD91_ZUPT_ACC_MG         30
#endif
#ifndef RD91_ZUPT_GYRO_DPS
#define RD91_ZUPT_GYRO_DPS       2.0f
#endif
/* 退出 MOVING 的 RMS 门限：桌面/键盘轻微振动不应阻止回 STILL */
#ifndef RD91_VEH_EXIT_RMS_MG
#define RD91_VEH_EXIT_RMS_MG     80U
#endif
/* 窗口内速度方向翻转超过这个次数，判为晃动而不是车辆移动 */
#ifndef RD91_VEH_MAX_REVERSALS
#define RD91_VEH_MAX_REVERSALS   2U
#endif

typedef enum
{
    IMU_VEH_UNKNOWN = 0,
    IMU_VEH_STILL,
    IMU_VEH_MOVING
} imu_veh_t;

void imu_app_init(void);
void imu_app_poll(void);

/* 控制台状态 */
void imu_app_status(void);
bool imu_app_shock_active(void);
uint16_t imu_app_peak_mg(void);
uint16_t imu_app_last_mg(void);
imu_veh_t imu_app_vehicle_state(void);
uint32_t imu_app_vehicle_disp_mm(void);

/* 调试：模拟一次冲击事件（走同一套入侵计数），用于无硬件敲击时验证 */
void imu_app_simulate_impact(void);

#ifdef __cplusplus
}
#endif
#endif /* __IMU_APP_H__ */
