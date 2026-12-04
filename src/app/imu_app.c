/**
 * @file    imu_app.c
 * @brief   台架 IMU 应用层：冲击检测 + 车辆移动判断
 *
 * 冲击：|a|（含重力，静止约 1000mg）
 *   |a| >= ENTER            报一次冲击事件
 *   |a| <  RELEASE 持续 GAP 事件结束
 *
 * 车辆：500ms 窗口，对去重力后的加速度积分两次得到位移：
 *   g 用慢速低通跟踪（重力/安装角度）
 *   v += (a - g) * dt
 *   s += v * dt
 *   晃动/敲击来回抵消，|s| 小；直线移动 |s| 大。
 * 阈值是台架起点，实测后调宏。
 */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#include "imu_app.h"
#include "imu.h"
#include "tick.h"
#include "alarm.h"
#include "hub_business.h"

typedef struct
{
    uint32_t next_ms;
    bool     read_pending;
    uint32_t read_at_ms;

    /* 冲击 */
    bool     active;
    bool     below;
    uint32_t start_ms;
    uint32_t below_ms;
    uint16_t peak_mg;
    uint16_t last_mg;
    uint16_t max_cur;
    uint16_t max_win;
    uint16_t max_hold;
    uint32_t i2c_err;

    /* 扰动日志（AnyMotion 边沿计数） */
    uint32_t motion_last;
    uint32_t motion_pending;
    uint32_t disturb_ms;

    /* 短时间多次冲击 -> 入侵 */
    uint32_t intr_ts[4];
    uint8_t  intr_idx;
    uint8_t  intr_n;
    bool     intr_latched;

    /* 车辆位移积分 */
    bool     fg_init;
    float    fg[3];        /* 重力方向（机体坐标，单位向量） */
    float    gyro_bias[3]; /* 陀螺零偏，原始 LSB */
    int32_t  vel[3];     /* 速度，um/s */
    int32_t  prev_vel[3];
    uint8_t  rev_cnt;    /* 窗口内速度方向翻转次数 */
    uint8_t  rev_last;
    int32_t  disp[3];    /* 窗口位移，um */
    int64_t  sum[3];
    int64_t  sq[3];
    uint32_t veh_rms;
    uint32_t win_start_ms;
    uint32_t win_n;
    imu_veh_t veh;
    uint8_t  enter_cnt;
    uint8_t  exit_cnt;
    uint32_t disp_mm;
} imu_app_t;

static imu_app_t s_app;

static const char *vehicle_name(imu_veh_t st)
{
    switch (st) {
        case IMU_VEH_STILL:  return "STILL";
        case IMU_VEH_MOVING: return "MOVING";
        default:             return "UNKNOWN";
    }
}

static void vehicle_set(imu_veh_t st, uint32_t mm, uint32_t now)
{
    if (st == s_app.veh) {
        return;
    }
    s_app.veh = st;
    /* 状态变化输出一行；静止只在从别的状态切回来时打印一次 */
    printf("[imu] vehicle %s disp=%lummsg t=%lus\r\n",
           vehicle_name(st), (unsigned long)mm,
           (unsigned long)(now / 1000U));
}

static void vehicle_window_reset(uint32_t now)
{
    s_app.win_start_ms = now;
    s_app.win_n = 0U;
    s_app.rev_cnt = 0U;
    /* 速度跨窗口保留：持续直线移动时 500ms 后仍有速度积分 */
    s_app.disp[0] = 0;
    s_app.disp[1] = 0;
    s_app.disp[2] = 0;
    s_app.sum[0] = 0;
    s_app.sum[1] = 0;
    s_app.sum[2] = 0;
    s_app.sq[0] = 0;
    s_app.sq[1] = 0;
    s_app.sq[2] = 0;
}

/* mg -> 积分：1mg = 0.00980665 m/s^2；4ms 一步时
 * dv(um/s) = mg * 39227 / 1000
 * ds(um)   = v(um/s) * 4 / 1000
 */
static void vehicle_add(const int32_t a[3], const int32_t gyro_raw[3])
{
    uint8_t i;
    float dt = (float)RD91_IMU_APP_PERIOD_MS / 1000.0f;
    float an[3];
    float amag;
    float w[3];

    /* 陀螺：减零偏，dps -> rad/s */
    for (i = 0U; i < 3U; i++) {
        w[i] = ((float)gyro_raw[i] - s_app.gyro_bias[i]) /
               RD91_GYRO_LSB_PER_DPS * 0.0174532925f;
    }

    /* 加速度计测得的重力方向（单位向量） */
    amag = sqrtf((float)a[0] * (float)a[0] +
                 (float)a[1] * (float)a[1] +
                 (float)a[2] * (float)a[2]);
    if (amag < 100.0f) {
        return;
    }
    an[0] = (float)a[0] / amag;
    an[1] = (float)a[1] / amag;
    an[2] = (float)a[2] / amag;

    if (!s_app.fg_init) {
        s_app.fg[0] = an[0];
        s_app.fg[1] = an[1];
        s_app.fg[2] = an[2];
        s_app.fg_init = true;
    } else {
        /* 互补滤波：陀螺预测重力方向，加速度计慢修正 */
        float gx = s_app.fg[0];
        float gy = s_app.fg[1];
        float gz = s_app.fg[2];
        float px = gx - (w[1] * gz - w[2] * gy) * dt;
        float py = gy - (w[2] * gx - w[0] * gz) * dt;
        float pz = gz - (w[0] * gy - w[1] * gx) * dt;
        float n;

        px += RD91_GYRO_COMP_K * (an[0] - px) * dt;
        py += RD91_GYRO_COMP_K * (an[1] - py) * dt;
        pz += RD91_GYRO_COMP_K * (an[2] - pz) * dt;

        n = sqrtf(px * px + py * py + pz * pz);
        if (n < 0.5f) {
            return;
        }
        s_app.fg[0] = px / n;
        s_app.fg[1] = py / n;
        s_app.fg[2] = pz / n;
    }

    /* 逐样本零速更新：接近静止时立刻清速度，避免窗口内积分漂移 */
    {
        float wmag = fabsf(w[0]) + fabsf(w[1]) + fabsf(w[2]);

        if (fabsf(amag - 1000.0f) < (float)RD91_ZUPT_ACC_MG &&
            wmag < RD91_ZUPT_GYRO_DPS * 0.0174532925f) {
            s_app.vel[0] = 0;
            s_app.vel[1] = 0;
            s_app.vel[2] = 0;
            s_app.prev_vel[0] = 0;
            s_app.prev_vel[1] = 0;
            s_app.prev_vel[2] = 0;
        }
    }

    for (i = 0U; i < 3U; i++) {
        int32_t res;

        s_app.sum[i] += a[i];
        s_app.sq[i] += (int64_t)a[i] * a[i];

        res = a[i] - (int32_t)(s_app.fg[i] * 1000.0f);
        if (res > RD91_VEH_ACC_CLAMP_MG) {
            res = RD91_VEH_ACC_CLAMP_MG;
        } else if (res < -RD91_VEH_ACC_CLAMP_MG) {
            res = -RD91_VEH_ACC_CLAMP_MG;
        }

        /* dv(um/s) = mg * 9.80665 * dt_ms；dt 用实际采样周期 */
        s_app.vel[i] += (int32_t)(((int64_t)res * 9807 *
                                    (int32_t)RD91_IMU_APP_PERIOD_MS) / 1000);
        /* 慢泄漏，抑制零偏积分漂移 */
        s_app.vel[i] -= s_app.vel[i] / 256;

        /* ds(um) = v(um/s) * dt_ms / 1000 */
        s_app.disp[i] += (int32_t)(((int64_t)s_app.vel[i] *
                                    (int32_t)RD91_IMU_APP_PERIOD_MS) / 1000);
    }
    {
        int64_t v2 = (int64_t)s_app.vel[0] * s_app.vel[0] +
                     (int64_t)s_app.vel[1] * s_app.vel[1] +
                     (int64_t)s_app.vel[2] * s_app.vel[2];
        int64_t p2 = (int64_t)s_app.prev_vel[0] * s_app.prev_vel[0] +
                     (int64_t)s_app.prev_vel[1] * s_app.prev_vel[1] +
                     (int64_t)s_app.prev_vel[2] * s_app.prev_vel[2];
        int64_t dot = (int64_t)s_app.vel[0] * s_app.prev_vel[0] +
                      (int64_t)s_app.vel[1] * s_app.prev_vel[1] +
                      (int64_t)s_app.vel[2] * s_app.prev_vel[2];

        /* 只在两边速度都 >0.05m/s 时统计方向翻转，避免噪声 */
        if (v2 > 2500000000LL && p2 > 2500000000LL && dot < 0) {
            if (s_app.rev_cnt < 0xFFU) {
                s_app.rev_cnt++;
            }
        }
        s_app.prev_vel[0] = s_app.vel[0];
        s_app.prev_vel[1] = s_app.vel[1];
        s_app.prev_vel[2] = s_app.vel[2];
    }

    s_app.win_n++;
}

static void vehicle_window_end(uint32_t now)
{
    uint32_t mm = 0U;
    uint32_t rms = 0U;
    uint8_t i;

    if (s_app.win_n >= RD91_VEH_MIN_SAMPLES) {
        uint64_t var_total = 0U;
        uint64_t s2 = (uint64_t)((int64_t)s_app.disp[0] * s_app.disp[0] +
                                 (int64_t)s_app.disp[1] * s_app.disp[1] +
                                 (int64_t)s_app.disp[2] * s_app.disp[2]);
        mm = imu_sqrt_u64(s2) / 1000U;

        for (i = 0U; i < 3U; i++) {
            int64_t mean = s_app.sum[i] / (int64_t)s_app.win_n;
            int64_t var = (s_app.sq[i] / (int64_t)s_app.win_n) - (mean * mean);
            if (var > 0) {
                var_total += (uint64_t)var;
            }
        }
        rms = imu_sqrt_u64(var_total);
    }
    s_app.disp_mm = mm;
    s_app.veh_rms = rms;

    if (s_app.win_n >= RD91_VEH_MIN_SAMPLES) {
        bool quiet = (rms < RD91_VEH_STILL_RMS_MG);
        bool exit_quiet = (rms < RD91_VEH_EXIT_RMS_MG);
        bool shaking = (s_app.rev_cnt > RD91_VEH_MAX_REVERSALS);

        if (quiet || shaking) {
            /* 零速更新：静止或纯晃动，速度清零 */
            s_app.vel[0] = 0;
            s_app.vel[1] = 0;
            s_app.vel[2] = 0;
            s_app.prev_vel[0] = 0;
            s_app.prev_vel[1] = 0;
            s_app.prev_vel[2] = 0;
        }

        if (s_app.veh == IMU_VEH_MOVING) {
            if (exit_quiet || shaking || mm <= RD91_VEH_EXIT_MM) {
                if (s_app.exit_cnt < 0xFFU) {
                    s_app.exit_cnt++;
                }
                if (s_app.exit_cnt >= RD91_VEH_EXIT_WINDOWS) {
                    s_app.enter_cnt = 0U;
                    s_app.vel[0] = 0;
                    s_app.vel[1] = 0;
                    s_app.vel[2] = 0;
                    s_app.prev_vel[0] = 0;
                    s_app.prev_vel[1] = 0;
                    s_app.prev_vel[2] = 0;
                    vehicle_set(IMU_VEH_STILL, exit_quiet ? 0U : mm, now);
                }
            } else {
                s_app.exit_cnt = 0U;
            }
        } else {
            if (!quiet && rms >= RD91_VEH_ENTER_RMS_MG &&
                !shaking && mm >= RD91_VEH_ENTER_MM) {
                s_app.exit_cnt = 0U;
                if (s_app.enter_cnt < 0xFFU) {
                    s_app.enter_cnt++;
                }
                if (s_app.enter_cnt >= RD91_VEH_ENTER_WINDOWS) {
                    vehicle_set(IMU_VEH_MOVING, mm, now);
                }
            } else {
                s_app.enter_cnt = 0U;
                if (s_app.veh == IMU_VEH_UNKNOWN) {
                    vehicle_set(IMU_VEH_STILL, quiet ? 0U : mm, now);
                }
            }
        }
    }

    s_app.rev_last = s_app.rev_cnt;
    vehicle_window_reset(now);
}

/* 上电静止采 1 秒陀螺零偏，顺便用平均加速度初始化重力方向 */
static void gyro_calibrate(void)
{
    imu_sample_t s;
    int64_t sg[3] = { 0, 0, 0 };
    int64_t sa[3] = { 0, 0, 0 };
    uint32_t n = 0U;
    uint32_t i;

    for (i = 0U; i < RD91_GYRO_CAL_SAMPLES; i++) {
        if (imu_read(&s)) {
            sg[0] += s.gx;
            sg[1] += s.gy;
            sg[2] += s.gz;
            sa[0] += s.ax;
            sa[1] += s.ay;
            sa[2] += s.az;
            n++;
        }
        tick_delay_ms(RD91_IMU_APP_PERIOD_MS);
    }

    if (n == 0U) {
        printf("[imu] gyro cal: no sample\r\n");
        return;
    }

    s_app.gyro_bias[0] = (float)sg[0] / (float)n;
    s_app.gyro_bias[1] = (float)sg[1] / (float)n;
    s_app.gyro_bias[2] = (float)sg[2] / (float)n;

    {
        float ax = (float)sa[0] / (float)n;
        float ay = (float)sa[1] / (float)n;
        float az = (float)sa[2] / (float)n;
        float amag = sqrtf(ax * ax + ay * ay + az * az);

        if (amag > 100.0f) {
            s_app.fg[0] = ax / amag;
            s_app.fg[1] = ay / amag;
            s_app.fg[2] = az / amag;
            s_app.fg_init = true;
        }
    }

    printf("[imu] gyro cal n=%lu bias=%ld/%ld/%ld raw\r\n",
           (unsigned long)n,
           (long)(sg[0] / (int64_t)n),
           (long)(sg[1] / (int64_t)n),
           (long)(sg[2] / (int64_t)n));
}

void imu_app_init(void)
{
    uint32_t now;

    memset(&s_app, 0, sizeof(s_app));
    s_app.veh = IMU_VEH_UNKNOWN;

    gyro_calibrate();

    now = tick_ms();
    s_app.next_ms = now + RD91_IMU_APP_PERIOD_MS;
    s_app.motion_last = imu_motion_count();
    vehicle_window_reset(now);
}

static void impact_record(uint32_t now)
{
    uint8_t i;
    uint8_t cnt = 0U;

    if (!alarm_is_armed() || alarm_is_auth()) {
        return;
    }

    s_app.intr_ts[s_app.intr_idx] = now;
    s_app.intr_idx = (uint8_t)((s_app.intr_idx + 1U) % 4U);
    if (s_app.intr_n < 4U) {
        s_app.intr_n++;
    }

    for (i = 0U; i < s_app.intr_n; i++) {
        if ((uint32_t)(now - s_app.intr_ts[i]) <= RD91_INTRUSION_WINDOW_MS) {
            cnt++;
        }
    }

    printf("[imu] impact window %u/%u in %lums\r\n",
           (unsigned)cnt, (unsigned)RD91_INTRUSION_COUNT,
           (unsigned long)RD91_INTRUSION_WINDOW_MS);

    if (cnt >= RD91_INTRUSION_COUNT && !s_app.intr_latched) {
        s_app.intr_latched = true;
        hub_business_impact(true);
        printf("[imu] INTRUSION: %u impacts in %lums (armed, no auth)\r\n",
               (unsigned)cnt, (unsigned long)RD91_INTRUSION_WINDOW_MS);
    }
}

static void impact_finish(uint32_t now)
{
    uint32_t dur = now - s_app.start_ms;

    s_app.active = false;
    s_app.below = false;

    /* 短脉冲才是冲击；持续加速度是手持移动，不计入侵 */
    if (dur <= RD91_IMPACT_REPORT_MAX_MS) {
        printf("[imu] impact |a|peak=%umg dur=%ums\r\n",
               (unsigned)s_app.peak_mg, (unsigned)dur);
        impact_record(now);
    }
    s_app.peak_mg = 0U;
}

void imu_app_poll(void)
{
    uint32_t now;
    imu_sample_t sample;
    bool got = false;
    uint32_t norm = 0U;
    int32_t mg[3];
    int32_t gyro_raw[3];

    now = tick_ms();

    if (imu_capture_active()) {
        /* 采集期间应用层让路，避免和 imu raw 抢总线 */
        s_app.next_ms = now + RD91_IMU_APP_PERIOD_MS;
        s_app.motion_last = imu_motion_count();
        s_app.motion_pending = 0U;
        return;
    }

    {
        bool due = false;

        if (RD91_IMU_APP_USE_DRDY && imu_drdy_take()) {
            s_app.read_pending = true;
            s_app.read_at_ms = now + RD91_IMU_APP_DRDY_DELAY_MS;
        }
        if (s_app.read_pending &&
            (int32_t)(now - s_app.read_at_ms) >= 0) {
            s_app.read_pending = false;
            due = true;
        }
        if ((int32_t)(now - s_app.next_ms) >= 0) {
            due = true;   /* DRDY 丢失时兜底 */
        }

        if (due) {
            s_app.next_ms = now + RD91_IMU_APP_PERIOD_MS;

            if (imu_read(&sample)) {
                got = true;
                mg[0] = imu_raw_to_mg(sample.ax);
                mg[1] = imu_raw_to_mg(sample.ay);
                mg[2] = imu_raw_to_mg(sample.az);
                gyro_raw[0] = sample.gx;
                gyro_raw[1] = sample.gy;
                gyro_raw[2] = sample.gz;
                norm = imu_accel_norm_mg(sample.ax, sample.ay, sample.az);
                s_app.last_mg = (uint16_t)norm;

                if (norm > s_app.max_cur) {
                    s_app.max_cur = (uint16_t)norm;
                }
                if (norm > s_app.max_hold) {
                    s_app.max_hold = (uint16_t)norm;
                }
            } else {
                s_app.i2c_err++;
            }
        }
    }

    if (got) {
        if (!s_app.active) {
            if (norm >= RD91_IMPACT_ENTER_MG) {
                s_app.active = true;
                s_app.start_ms = now;
                s_app.peak_mg = (uint16_t)norm;
                s_app.below = false;
            }
        } else {
            if (norm > s_app.peak_mg) {
                s_app.peak_mg = (uint16_t)norm;
            }

            if (norm < RD91_IMPACT_RELEASE_MG) {
                if (!s_app.below) {
                    s_app.below = true;
                    s_app.below_ms = now;
                } else if ((uint32_t)(now - s_app.below_ms) >= RD91_IMPACT_GAP_MS) {
                    impact_finish(now);
                }
            } else {
                s_app.below = false;
            }

            if (s_app.active &&
                (uint32_t)(now - s_app.start_ms) >= RD91_IMPACT_MAX_MS) {
                impact_finish(now);
            }
        }

        /* 冲击和车辆是两条独立判据：直线移动也可能超过冲击阈值，
         * 不能把冲击期间的样本从位移积分里剔除。 */
        vehicle_add(mg, gyro_raw);
    }

    {
        uint32_t mc = imu_motion_count();

        if (mc != s_app.motion_last) {
            s_app.motion_pending += mc - s_app.motion_last;
            s_app.motion_last = mc;
        }
        if (s_app.motion_pending >= 3U && !s_app.active &&
            (uint32_t)(now - s_app.disturb_ms) >= 500U) {
            printf("[imu] disturbance edges=%lu\r\n",
                   (unsigned long)s_app.motion_pending);
            s_app.motion_pending = 0U;
            s_app.disturb_ms = now;
        }
    }

    if (s_app.intr_latched && (!alarm_is_armed() || alarm_is_auth())) {
        s_app.intr_latched = false;
        s_app.intr_n = 0U;
        s_app.intr_idx = 0U;
        hub_business_impact(false);
        hub_business_fog(false);
        printf("[imu] intrusion cleared\r\n");
    }

    if ((uint32_t)(now - s_app.win_start_ms) >= RD91_VEH_WINDOW_MS) {
        s_app.max_win = s_app.max_cur;
        s_app.max_cur = 0U;
        vehicle_window_end(now);
    }
}

void imu_app_status(void)
{
    printf("[imu] algo: shock=%d peak=%umg last=%umg max1s=%umg maxhold=%umg "
           "err=%lu | vehicle=%s disp=%lummsg rms=%lumg rev=%u "
           "(enter=%umm exit=%umm %uw/%uw)\r\n",
           s_app.active ? 1 : 0,
           (unsigned)s_app.peak_mg, (unsigned)s_app.last_mg,
           (unsigned)s_app.max_win, (unsigned)s_app.max_hold,
           (unsigned long)s_app.i2c_err,
           vehicle_name(s_app.veh), (unsigned long)s_app.disp_mm,
           (unsigned long)s_app.veh_rms, (unsigned)s_app.rev_last,
           (unsigned)RD91_VEH_ENTER_MM, (unsigned)RD91_VEH_EXIT_MM,
           (unsigned)RD91_VEH_ENTER_WINDOWS, (unsigned)RD91_VEH_EXIT_WINDOWS);
}

bool imu_app_shock_active(void)
{
    return s_app.active;
}

uint16_t imu_app_peak_mg(void)
{
    return s_app.peak_mg;
}

uint16_t imu_app_last_mg(void)
{
    return s_app.last_mg;
}

imu_veh_t imu_app_vehicle_state(void)
{
    return s_app.veh;
}

uint32_t imu_app_vehicle_disp_mm(void)
{
    return s_app.disp_mm;
}

void imu_app_simulate_impact(void)
{
    impact_record(tick_ms());
}
