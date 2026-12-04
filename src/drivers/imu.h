/**
 * @file    imu.h
 * @brief   QMI8A01z 六轴 IMU（I2C1）—— 探测、Any-Motion、5 秒采样
 *
 * 接线（台架 STB 评估板）：
 *   SCL -> PA1, SDA -> PA0 (I2C1, AF4, 100k)
 *   模块 INT1 -> PB13 (EXTI13) —— Any-Motion 活动事件
 *   模块 INT2（数据就绪）不接
 *   地址 0x6A(SA0 高/悬空) 或 0x6B(SA0 低)；WHO_AM_I(0x00) = 0x05
 *
 * 注意：不要用 PB11。PB11 是 EXTI11，与充电器 INT(PC11/EXTI11) 冲突。
 *
 * 老驱动（算法与寄存器序列的来源）：
 *   Anti-Theft Fogging System/rd91-controller-fw/drivers/imu_qmi8a01z.c
 */
#ifndef __IMU_H__
#define __IMU_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define IMU_I2C_ADDR_SA0_HIGH   0x6AU
#define IMU_I2C_ADDR_SA0_LOW    0x6BU
#define IMU_REG_WHO_AM_I        0x00U
#define IMU_WHO_AM_I_VALUE      0x05U

/* I2C1 总线速率，与充电器/CW2217 统一用 400k */
#ifndef RD91_IMU_I2C_SPEED
#define RD91_IMU_I2C_SPEED      400000U
#endif

/* 加速度量程：0=±2g，1=±4g，2=±8g，3=±16g。
 * ±8g 能看到 2g 以上的冲击峰值，1 LSB≈0.244mg；±2g 容易削顶。 */
#ifndef RD91_IMU_ACCEL_FS_CODE
#define RD91_IMU_ACCEL_FS_CODE  2U
#endif

/* 加速度 ODR（CTRL2.aODR）：
 *   3=1000Hz, 4=500Hz, 5=250Hz, 6=125Hz, 7=62.5Hz, 8=31.25Hz
 * 250Hz 是台架折中：Any-Motion 响应约 4ms，能抓住大部分敲击，
 * 功耗和总线压力又比 1000Hz 低。要抓极窄的撞击尖峰可改回 3。 */
#ifndef RD91_IMU_ACCEL_ODR_CODE
#define RD91_IMU_ACCEL_ODR_CODE 5U
#endif

/* 陀螺仪：demo 阶段打开，用于姿态/重力补偿。
 * G452 方案不依赖这块板的 IMU，这里只服务台架演示。 */
#ifndef RD91_IMU_GYRO_EN
#define RD91_IMU_GYRO_EN        1
#endif

/* Any-Motion：判定的是“相邻采样差值”，单位 1/32g，不是总模长。
 * 4 LSB = 0.125g，对应 0~200mg 的扰动范围；太敏感时调到 8。 */
#ifndef RD91_IMU_ANYM_THR_LSB
#define RD91_IMU_ANYM_THR_LSB   4U
#endif
/* 连续多少个超阈值采样才触发（单位：样本）。1 = 第一个样本就触发。 */
#ifndef RD91_IMU_ANYM_WINDOW_SAMPLES
#define RD91_IMU_ANYM_WINDOW_SAMPLES 1U
#endif
/* 参与检测的轴：bit0=X, bit1=Y, bit2=Z。 */
#ifndef RD91_IMU_ANYM_AXIS_EN
#define RD91_IMU_ANYM_AXIS_EN   0x07U
#endif
/* 0 = 任一轴满足即触发（OR）；1 = 三轴同时满足（AND）。 */
#ifndef RD91_IMU_ANYM_AXIS_AND
#define RD91_IMU_ANYM_AXIS_AND  0U
#endif

/* 5 秒采样：软件轮询周期（ms）。10ms = 100Hz，与老工程的软件采样一致。 */
#define RD91_IMU_CAP_PERIOD_MS  10U
#define RD91_IMU_CAP_MAX_SEC    30U

typedef struct
{
    int16_t ax, ay, az;   /* 加速度原始值 */
    int16_t gx, gy, gz;   /* 角速度原始值（陀螺关闭时为 0） */
} imu_sample_t;

/* 初始化 I2C1、探测器件并下发配置；成功返回 true，并把实际地址写入 *addr。
 * 配置失败时仍返回 true（器件在），可用 imu_configured() 区分。 */
bool imu_probe(uint8_t *addr);

/* 读一次六轴原始值；未探测到/总线失败返回 false */
bool imu_read(imu_sample_t *sample);

/* 是否已探测到器件 / 是否已成功下发配置 */
bool imu_present(void);
bool imu_configured(void);

/* 原始值转 mg（按 RD91_IMU_ACCEL_FS_CODE） */
int32_t imu_raw_to_mg(int16_t raw);

/* 三轴合矢量 |a|，单位 mg（含重力） */
uint32_t imu_accel_norm_mg(int16_t ax, int16_t ay, int16_t az);

/* 整数平方根（供应用层算 RMS 用） */
uint32_t imu_sqrt_u64(uint64_t v);

/* 读 STATUS1.AnyMotion 状态位（读后芯片可能自动清） */
bool imu_any_motion_status(void);

/* 回读关键配置寄存器，确认写入是否真的生效 */
void imu_dump_regs(void);

/* 非阻塞 5 秒采样：start 后由主循环调用 poll，按 100Hz 取数，
 * 每秒打印一行统计，结束时打印总统计。seconds 夹在 1..30。 */
bool imu_capture_start(uint16_t seconds);
/* 原始数据模式：每样本一行 CSV "t_ms,ax_mg,ay_mg,az_mg,|a|_mg" */
bool imu_capture_start_raw(uint16_t seconds);
void imu_capture_poll(void);
bool imu_capture_active(void);

/* 模块 INT1 -> PB13：Any-Motion 活动事件，推挽、上升沿。
 * 模块 INT2 -> PB12：数据就绪 DRDY，推挽、上升沿。 */
uint32_t imu_motion_count(void);
bool imu_motion_level(void);
void imu_motion_irq_handler(void);
uint32_t imu_drdy_count(void);
bool imu_drdy_level(void);
bool imu_drdy_take(void);
void imu_drdy_irq_handler(void);

#ifdef __cplusplus
}
#endif
#endif /* __IMU_H__ */
