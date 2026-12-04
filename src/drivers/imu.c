/**
 * @file    imu.c
 * @brief   QMI8A01z 驱动：探测、Any-Motion、突发读、5 秒采样
 *
 * 寄存器序列来自老工程 drivers/imu_qmi8a01z.c：
 *   1) CTRL7=0 关闭传感器
 *   2) CTRL8=0x80 选 CTRL9 握手走 STATUSINT（不占 INT1）
 *   3) CTRL1=0x40 小端 + 地址自增
 *   4) CTRL2 量程 + ODR
 *   5) CTRL9=0x0E 下发 Any-Motion 两批参数（CAL1_L..CAL4_H）
 *   6) CTRL7=0x01 打开加速度计
 *   7) CTRL8=0x80|0x40|0x02 运动事件走 INT1（板上的 PB13）
 *   8) CTRL1 同时打开 INT1/INT2：INT1=Any-Motion(PB13)，INT2=DRDY(PB12)
 *
 * I2C 访问全部在调用者线程；EXTI 只累加计数。
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "imu.h"
#include "board.h"
#include "tick.h"
#include "n32wb033.h"
#include "n32wb033_gpio.h"
#include "n32wb033_rcc.h"
#include "n32wb033_i2c.h"
#include "n32wb033_exti.h"
#include "misc.h"

#define IMU_I2C          I2C1
#define IMU_I2C_CLK      RCC_APB1_PERIPH_I2C1
#define IMU_GPIO_CLK     RCC_APB2_PERIPH_GPIOA
#define IMU_I2C_SPEED    RD91_I2C1_SPEED
#define IMU_TIMEOUT      0x8000U

#define IMU_REG_CTRL1    0x02U
#define IMU_REG_CTRL2    0x03U
#define IMU_REG_CTRL3    0x04U
#define IMU_REG_CTRL7    0x08U
#define IMU_REG_CTRL8    0x09U
#define IMU_REG_CTRL9    0x0AU
#define IMU_REG_CAL1_L   0x0BU   /* CAL1_L..CAL4_H 连续 8 字节 */
#define IMU_REG_STATUSINT 0x2DU
#define IMU_REG_STATUS0  0x2EU
#define IMU_REG_STATUS1  0x2FU
#define IMU_REG_TIMESTAMP 0x30U
#define IMU_REG_AX_L     0x35U   /* AX..GZ 连续 12 字节 */

#define IMU_CTRL9_CMD_CONFIGURE_MOTION 0x0EU
#define IMU_CTRL9_CMD_ACK              0x00U
#define IMU_STATUSINT_CMD_DONE         0x80U
#define IMU_STATUS1_ANYMOTION          0x20U

#define IMU_CTRL1_ADDR_INC  (1U << 6)
#define IMU_CTRL1_INT2_EN   (1U << 4)
#define IMU_CTRL1_INT1_EN   (1U << 3)
#define IMU_CTRL7_DRDY_DIS  (1U << 5)
#define IMU_CTRL7_GEN       (1U << 1)
#define IMU_CTRL7_AEN       (1U << 0)
#define IMU_CTRL8_CTRL9_VIA_STATUSINT (1U << 7)
#define IMU_CTRL8_ACTIVITY_INT1       (1U << 6)
#define IMU_CTRL8_ANYMOTION_EN        (1U << 1)
#define IMU_MOTION_CTRL_ANY_AXIS_AND  (1U << 3)
#define IMU_MOTION_PARAM_SET_1        0x01U   /* CAL4_H：第 1 批参数 */
#define IMU_MOTION_PARAM_SET_2        0x02U   /* CAL4_H：第 2 批参数 */

static bool    s_present;
static bool    s_configured;
static uint8_t s_addr;
static volatile uint32_t s_motion_edges;
static volatile uint32_t s_drdy_edges;
static volatile bool     s_drdy_pending;

/* ---------------- 5 秒采样状态 ---------------- */
typedef struct
{
    bool     active;
    bool     raw;
    uint32_t start_ms;
    uint32_t end_ms;
    uint32_t next_ms;
    uint32_t win_start_ms;
    uint32_t sec;

    uint32_t win_n;
    uint32_t win_err;
    int32_t  win_min[3];
    int32_t  win_max[3];
    int64_t  win_sum[3];
    int64_t  win_sq[3];
    uint32_t win_norm_max;
    uint32_t win_anym;
    uint32_t anym_count;

    uint32_t total_n;
    uint32_t total_err;
    int32_t  min[3];
    int32_t  max[3];
    int64_t  sum[3];
    int64_t  sq[3];
    uint32_t norm_max;

    uint32_t motion_last;
    uint32_t drdy_last;
} imu_cap_t;

static imu_cap_t s_cap;

static uint32_t imu_isqrt64(uint64_t v)
{
    uint64_t x, y;

    if (v == 0U) {
        return 0U;
    }
    x = v;
    y = (x + 1U) / 2U;
    while (y < x) {
        x = y;
        y = (x + (v / x)) / 2U;
    }
    return (uint32_t)x;
}

static void imu_int_init(void)
{
    GPIO_InitType gpio;
    EXTI_InitType exti;
    NVIC_InitType nvic;

    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOB | RCC_APB2_PERIPH_AFIO, ENABLE);

    GPIO_InitStruct(&gpio);
    gpio.GPIO_Mode = GPIO_MODE_INPUT;
    gpio.GPIO_Pull = GPIO_PULL_DOWN;   /* 输出未使能时高阻，下拉保证电平确定 */
    gpio.Pin = BOARD_IMU_INT_PIN;
    GPIO_InitPeripheral(BOARD_IMU_INT_PORT, &gpio);
    gpio.Pin = BOARD_IMU_DRDY_PIN;
    GPIO_InitPeripheral(BOARD_IMU_DRDY_PORT, &gpio);

    GPIO_ConfigEXTILine(BOARD_IMU_INT_PORTSRC, BOARD_IMU_INT_PINSRC);
    GPIO_ConfigEXTILine(BOARD_IMU_DRDY_PORTSRC, BOARD_IMU_DRDY_PINSRC);

    EXTI_InitStruct(&exti);
    exti.EXTI_Mode    = EXTI_Mode_Interrupt;
    exti.EXTI_Trigger = EXTI_Trigger_Rising;
    exti.EXTI_LineCmd = ENABLE;
    exti.EXTI_Line    = BOARD_IMU_INT_EXTI;
    EXTI_InitPeripheral(&exti);
    exti.EXTI_Line    = BOARD_IMU_DRDY_EXTI;
    EXTI_InitPeripheral(&exti);

    nvic.NVIC_IRQChannel         = BOARD_IMU_EXTI_IRQn;
    nvic.NVIC_IRQChannelPriority = NVIC_PRIORITY_2;
    nvic.NVIC_IRQChannelCmd      = ENABLE;
    NVIC_Init(&nvic);
}

void imu_motion_irq_handler(void)
{
    s_motion_edges++;
}

uint32_t imu_motion_count(void) { return s_motion_edges; }

bool imu_motion_level(void)
{
    return (GPIO_ReadInputDataBit(BOARD_IMU_INT_PORT, BOARD_IMU_INT_PIN) == Bit_SET);
}

void imu_drdy_irq_handler(void)
{
    s_drdy_edges++;
    s_drdy_pending = true;
}

uint32_t imu_drdy_count(void) { return s_drdy_edges; }

bool imu_drdy_level(void)
{
    return (GPIO_ReadInputDataBit(BOARD_IMU_DRDY_PORT, BOARD_IMU_DRDY_PIN) == Bit_SET);
}

bool imu_drdy_take(void)
{
    bool f;

    __disable_irq();
    f = s_drdy_pending;
    s_drdy_pending = false;
    __enable_irq();
    return f;
}

static void imu_i2c_init(void)
{
    GPIO_InitType gpio;
    I2C_InitType  i2c;

    RCC_EnableAPB1PeriphClk(IMU_I2C_CLK, ENABLE);
    RCC_EnableAPB2PeriphClk(IMU_GPIO_CLK, ENABLE);

    /* 开漏 + 上拉（模块侧可能已有 4.7k，这里只保留弱的内部上拉） */
    GPIO_InitStruct(&gpio);
    gpio.GPIO_Mode      = GPIO_MODE_AF_OD;
    gpio.GPIO_Pull      = GPIO_PULL_UP;
    gpio.GPIO_Alternate = BOARD_IMU_AF;
    gpio.GPIO_Current   = GPIO_DS_2MA;

    gpio.Pin = BOARD_IMU_SCL_PIN;
    GPIO_InitPeripheral(BOARD_IMU_SCL_PORT, &gpio);

    gpio.Pin = BOARD_IMU_SDA_PIN;
    GPIO_InitPeripheral(BOARD_IMU_SDA_PORT, &gpio);

    I2C_DeInit(IMU_I2C);
    I2C_InitStruct(&i2c);
    i2c.BusMode     = I2C_BUSMODE_I2C;
    i2c.FmDutyCycle = I2C_FMDUTYCYCLE_2;
    i2c.OwnAddr1    = 0x30U;
    i2c.AckEnable   = I2C_ACKEN;
    i2c.AddrMode    = I2C_ADDR_MODE_7BIT;
    i2c.ClkSpeed    = IMU_I2C_SPEED;
    I2C_Init(IMU_I2C, &i2c);
    I2C_Enable(IMU_I2C, ENABLE);
}

/* 总线恢复：SDA/SCL 被从机拉死时，手打 9 个 SCL + STOP，再重配 I2C。
 * 台架模块只有弱上拉、杜邦线又长，400k 下偶尔会锁死；恢复后重试一次。 */
static void imu_bus_recover(void)
{
    GPIO_InitType gpio;
    uint8_t i;

    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA, ENABLE);

    GPIO_InitStruct(&gpio);
    gpio.GPIO_Mode    = GPIO_MODE_OUTPUT_OD;
    gpio.GPIO_Pull    = GPIO_PULL_UP;
    gpio.GPIO_Current = GPIO_DS_2MA;

    gpio.Pin = BOARD_IMU_SCL_PIN;
    GPIO_InitPeripheral(BOARD_IMU_SCL_PORT, &gpio);
    gpio.Pin = BOARD_IMU_SDA_PIN;
    GPIO_InitPeripheral(BOARD_IMU_SDA_PORT, &gpio);

    GPIO_SetBits(BOARD_IMU_SCL_PORT, BOARD_IMU_SCL_PIN);
    GPIO_SetBits(BOARD_IMU_SDA_PORT, BOARD_IMU_SDA_PIN);
    delay_us(5U);

    for (i = 0U; i < 9U; i++) {
        GPIO_ResetBits(BOARD_IMU_SCL_PORT, BOARD_IMU_SCL_PIN);
        delay_us(5U);
        GPIO_SetBits(BOARD_IMU_SCL_PORT, BOARD_IMU_SCL_PIN);
        delay_us(5U);
    }

    /* STOP: SDA 在 SCL 高时由低变高 */
    GPIO_ResetBits(BOARD_IMU_SDA_PORT, BOARD_IMU_SDA_PIN);
    delay_us(5U);
    GPIO_SetBits(BOARD_IMU_SCL_PORT, BOARD_IMU_SCL_PIN);
    delay_us(5U);
    GPIO_SetBits(BOARD_IMU_SDA_PORT, BOARD_IMU_SDA_PIN);
    delay_us(5U);

    imu_i2c_init();
}

/* 连续读寄存器：START -> 地址W -> 寄存器 -> 重启 -> 地址R -> N 字节 -> STOP
 * 需要 CTRL1.ADDR_AI=1（配置里已经打开）。 */
static bool imu_read_bytes(uint8_t addr7, uint8_t reg, uint8_t *buf, uint8_t len)
{
    uint32_t timeout;
    uint8_t  addr8 = (uint8_t)(addr7 << 1);
    uint8_t  i;

    if (len == 0U) {
        return false;
    }

    timeout = IMU_TIMEOUT;
    while (I2C_GetFlag(IMU_I2C, I2C_FLAG_BUSY)) {
        if (--timeout == 0U) {
            return false;
        }
    }

    I2C_GenerateStart(IMU_I2C, ENABLE);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_MODE_FLAG)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_SendAddr7bit(IMU_I2C, addr8, I2C_DIRECTION_SEND);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_TXMODE_FLAG)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_SendData(IMU_I2C, reg);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_DATA_SENDED)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_ConfigAck(IMU_I2C, ENABLE);
    I2C_GenerateStart(IMU_I2C, ENABLE);   /* repeated START */
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_MODE_FLAG)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_SendAddr7bit(IMU_I2C, addr8, I2C_DIRECTION_RECV);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_RXMODE_FLAG)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    (void)IMU_I2C->STS1;   /* 清 ADDR */
    (void)IMU_I2C->STS2;

    for (i = 0U; i < len; i++) {
        if ((uint8_t)(i + 1U) == len) {
            I2C_ConfigAck(IMU_I2C, DISABLE);   /* 最后一字节回 NACK */
        }
        timeout = IMU_TIMEOUT;
        while (!I2C_GetFlag(IMU_I2C, I2C_FLAG_RXDATNE)) {
            if (--timeout == 0U) {
                goto fail;
            }
        }
        buf[i] = (uint8_t)I2C_RecvData(IMU_I2C);
    }

    I2C_GenerateStop(IMU_I2C, ENABLE);
    I2C_ConfigAck(IMU_I2C, ENABLE);
    return true;

fail:
    I2C_GenerateStop(IMU_I2C, ENABLE);
    I2C_ConfigAck(IMU_I2C, ENABLE);
    return false;
}

/* 单字节写：START -> 地址W -> 寄存器 -> 数据 -> STOP */
static bool imu_write_reg(uint8_t addr7, uint8_t reg, uint8_t val)
{
    uint32_t timeout;
    uint8_t  addr8 = (uint8_t)(addr7 << 1);

    timeout = IMU_TIMEOUT;
    while (I2C_GetFlag(IMU_I2C, I2C_FLAG_BUSY)) {
        if (--timeout == 0U) {
            return false;
        }
    }

    I2C_GenerateStart(IMU_I2C, ENABLE);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_MODE_FLAG)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_SendAddr7bit(IMU_I2C, addr8, I2C_DIRECTION_SEND);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_TXMODE_FLAG)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_SendData(IMU_I2C, reg);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_DATA_SENDED)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_SendData(IMU_I2C, val);
    timeout = IMU_TIMEOUT;
    while (!I2C_CheckEvent(IMU_I2C, I2C_EVT_MASTER_DATA_SENDED)) {
        if (--timeout == 0U) {
            goto fail;
        }
    }

    I2C_GenerateStop(IMU_I2C, ENABLE);
    return true;

fail:
    I2C_GenerateStop(IMU_I2C, ENABLE);
    return false;
}

/* CTRL9 命令：写命令 -> 轮询 STATUSINT.CmdDone -> 写 ACK */
static bool imu_ctrl9_exec(uint8_t cmd)
{
    uint32_t start = tick_ms();
    uint8_t  status = 0U;

    if (!imu_write_reg(s_addr, IMU_REG_CTRL9, cmd)) {
        return false;
    }

    do {
        if (!imu_read_bytes(s_addr, IMU_REG_STATUSINT, &status, 1U)) {
            return false;
        }
        if ((status & IMU_STATUSINT_CMD_DONE) != 0U) {
            break;
        }
    } while ((uint32_t)(tick_ms() - start) < 50U);

    if ((status & IMU_STATUSINT_CMD_DONE) == 0U) {
        return false;
    }
    return imu_write_reg(s_addr, IMU_REG_CTRL9, IMU_CTRL9_CMD_ACK);
}

/* Any-Motion 参数分两批写同一组 CAL 寄存器，用 CAL4_H 区分批次 */
static bool imu_motion_config(void)
{
    uint8_t set1[8];
    uint8_t set2[8];
    uint8_t mode = (uint8_t)(RD91_IMU_ANYM_AXIS_EN & 0x07U);
    uint8_t i;

    if (RD91_IMU_ANYM_AXIS_AND != 0U) {
        mode |= IMU_MOTION_CTRL_ANY_AXIS_AND;
    }

    set1[0] = (uint8_t)RD91_IMU_ANYM_THR_LSB;   /* AnyMotionXThr */
    set1[1] = (uint8_t)RD91_IMU_ANYM_THR_LSB;   /* AnyMotionYThr */
    set1[2] = (uint8_t)RD91_IMU_ANYM_THR_LSB;   /* AnyMotionZThr */
    set1[3] = 0U;                                /* NoMotionXThr，未启用 */
    set1[4] = 0U;                                /* NoMotionYThr */
    set1[5] = 0U;                                /* NoMotionZThr */
    set1[6] = mode;                              /* MOTION_MODE_CTRL */
    set1[7] = IMU_MOTION_PARAM_SET_1;

    set2[0] = (uint8_t)RD91_IMU_ANYM_WINDOW_SAMPLES; /* AnyMotionWindow */
    set2[1] = 0U;
    set2[2] = 0U;
    set2[3] = 0U;
    set2[4] = 0U;
    set2[5] = 0U;
    set2[6] = 0U;
    set2[7] = IMU_MOTION_PARAM_SET_2;

    for (i = 0U; i < 8U; i++) {
        if (!imu_write_reg(s_addr, (uint8_t)(IMU_REG_CAL1_L + i), set1[i])) {
            return false;
        }
    }
    if (!imu_ctrl9_exec(IMU_CTRL9_CMD_CONFIGURE_MOTION)) {
        return false;
    }

    for (i = 0U; i < 8U; i++) {
        if (!imu_write_reg(s_addr, (uint8_t)(IMU_REG_CAL1_L + i), set2[i])) {
            return false;
        }
    }
    return imu_ctrl9_exec(IMU_CTRL9_CMD_CONFIGURE_MOTION);
}

static bool imu_configure(void)
{
    uint8_t ctrl2;
    uint8_t ctrl7;

    if (!s_present) {
        return false;
    }

    /* 配置期间先关闭传感器；CTRL9 握手走寄存器，不占 INT1 */
    if (!imu_write_reg(s_addr, IMU_REG_CTRL7, 0x00U) ||
        !imu_write_reg(s_addr, IMU_REG_CTRL8, IMU_CTRL8_CTRL9_VIA_STATUSINT) ||
        !imu_write_reg(s_addr, IMU_REG_CTRL1, IMU_CTRL1_ADDR_INC)) {
        return false;
    }

    ctrl2 = (uint8_t)(((RD91_IMU_ACCEL_FS_CODE & 0x07U) << 4) |
                      (RD91_IMU_ACCEL_ODR_CODE & 0x0FU));
    if (!imu_write_reg(s_addr, IMU_REG_CTRL2, ctrl2)) {
        return false;
    }

#if RD91_IMU_GYRO_EN
    if (!imu_write_reg(s_addr, IMU_REG_CTRL3, 0x76U)) {  /* ±2048dps, 100Hz */
        return false;
    }
#endif

    if (!imu_motion_config()) {
        return false;
    }

    /* 与老板驱动一致：只开加速度计；DRDY 不在这里屏蔽。
     * 若发现 motion 计数跟着 ODR 跑（250/s），再把 DRDY_DIS 打开。 */
    ctrl7 = IMU_CTRL7_AEN;
#if RD91_IMU_GYRO_EN
    ctrl7 |= IMU_CTRL7_GEN;
#endif
    if (!imu_write_reg(s_addr, IMU_REG_CTRL7, ctrl7)) {
        return false;
    }

    /* 活动事件走芯片 INT1（模块 INT1 -> PB13），与老板驱动一致 */
    if (!imu_write_reg(s_addr, IMU_REG_CTRL8,
                       (uint8_t)(IMU_CTRL8_CTRL9_VIA_STATUSINT |
                                 IMU_CTRL8_ACTIVITY_INT1 |
                                 IMU_CTRL8_ANYMOTION_EN))) {
        return false;
    }

    /* 最后再打开 INT1/INT2 推挽输出：INT1=Any-Motion，INT2=DRDY */
    if (!imu_write_reg(s_addr, IMU_REG_CTRL1,
                       (uint8_t)(IMU_CTRL1_ADDR_INC | IMU_CTRL1_INT1_EN |
                                 IMU_CTRL1_INT2_EN))) {
        return false;
    }

    tick_delay_ms(30U);
    s_configured = true;
    return true;
}

bool imu_probe(uint8_t *addr)
{
    uint8_t id = 0U;
    static const uint8_t addrs[2] = { IMU_I2C_ADDR_SA0_HIGH, IMU_I2C_ADDR_SA0_LOW };
    uint8_t i;
    uint8_t attempt;

    s_present = false;
    s_configured = false;
    imu_i2c_init();

    for (attempt = 0U; attempt < 2U; attempt++) {
        for (i = 0U; i < 2U; i++) {
            if (imu_read_bytes(addrs[i], IMU_REG_WHO_AM_I, &id, 1U) &&
                id == IMU_WHO_AM_I_VALUE) {
                s_present = true;
                s_addr = addrs[i];
                imu_int_init();
                (void)imu_configure();
                if (addr != NULL) {
                    *addr = s_addr;
                }
                return true;
            }
        }
        if (attempt == 0U) {
            imu_bus_recover();   /* 总线可能被上一次异常事务拉死 */
        }
    }

    return false;
}

bool imu_read(imu_sample_t *sample)
{
    uint8_t b[19];
    uint8_t b2[19];

    if (sample == NULL || !s_present) {
        return false;
    }
    if (!s_configured && !imu_configure()) {
        return false;
    }

    /* 0x2E..0x40：STATUS0/1、样本计数、温度、三轴加速度、三轴陀螺。
     * 输出寄存器不锁存，且这条台架总线上偶发字节丢失；连读两帧，
     * 样本计数+12 字节数据完全一致才采用。 */
    if (!imu_read_bytes(s_addr, IMU_REG_STATUS0, b, (uint8_t)sizeof(b))) {
        imu_bus_recover();
        if (!imu_read_bytes(s_addr, IMU_REG_STATUS0, b, (uint8_t)sizeof(b))) {
            return false;
        }
    }
    if (!imu_read_bytes(s_addr, IMU_REG_STATUS0, b2, (uint8_t)sizeof(b2))) {
        return false;
    }
    if (memcmp(&b[2], &b2[2], 3U) != 0 ||
        memcmp(&b[7], &b2[7], 12U) != 0) {
        return false;
    }

    sample->ax = (int16_t)((uint16_t)b[7]  | ((uint16_t)b[8]  << 8));
    sample->ay = (int16_t)((uint16_t)b[9]  | ((uint16_t)b[10] << 8));
    sample->az = (int16_t)((uint16_t)b[11] | ((uint16_t)b[12] << 8));
    sample->gx = (int16_t)((uint16_t)b[13] | ((uint16_t)b[14] << 8));
    sample->gy = (int16_t)((uint16_t)b[15] | ((uint16_t)b[16] << 8));
    sample->gz = (int16_t)((uint16_t)b[17] | ((uint16_t)b[18] << 8));
    return true;
}

bool imu_present(void)
{
    return s_present;
}

bool imu_configured(void)
{
    return s_configured;
}

int32_t imu_raw_to_mg(int16_t raw)
{
    int32_t lsb_per_g;

    switch (RD91_IMU_ACCEL_FS_CODE) {
        case 0U:  lsb_per_g = 16384; break;
        case 1U:  lsb_per_g = 8192;  break;
        case 2U:  lsb_per_g = 4096;  break;
        default:  lsb_per_g = 2048;  break;
    }
    return ((int32_t)raw * 1000) / lsb_per_g;
}

uint32_t imu_accel_norm_mg(int16_t ax, int16_t ay, int16_t az)
{
    int32_t x = imu_raw_to_mg(ax);
    int32_t y = imu_raw_to_mg(ay);
    int32_t z = imu_raw_to_mg(az);

    return imu_isqrt64((uint64_t)((int64_t)x * x + (int64_t)y * y +
                                  (int64_t)z * z));
}

uint32_t imu_sqrt_u64(uint64_t v)
{
    return imu_isqrt64(v);
}

bool imu_any_motion_status(void)
{
    uint8_t v = 0U;

    if (!s_present) {
        return false;
    }
    if (!imu_read_bytes(s_addr, IMU_REG_STATUS1, &v, 1U)) {
        return false;
    }
    return (v & IMU_STATUS1_ANYMOTION) != 0U;
}

void imu_dump_regs(void)
{
    static const uint8_t regs[] = {
        0x00U, 0x02U, 0x03U, 0x04U, 0x08U, 0x09U, 0x0AU,
        0x2DU, 0x2EU, 0x2FU
    };
    uint8_t cal[8];
    uint8_t v;
    uint8_t i;

    if (!s_present) {
        printf("imu: not present\r\n");
        return;
    }

    printf("[imu] regs @0x%02X:\r\n", s_addr);
    for (i = 0U; i < (uint8_t)sizeof(regs); i++) {
        if (imu_read_bytes(s_addr, regs[i], &v, 1U)) {
            printf("  %02X = %02X\r\n", regs[i], v);
        } else {
            printf("  %02X = read fail\r\n", regs[i]);
        }
    }

    if (imu_read_bytes(s_addr, IMU_REG_CAL1_L, cal, (uint8_t)sizeof(cal))) {
        printf("  CAL 0B..12 =");
        for (i = 0U; i < (uint8_t)sizeof(cal); i++) {
            printf(" %02X", cal[i]);
        }
        printf("\r\n");
    } else {
        printf("  CAL 0B..12 = read fail\r\n");
    }
}

/* ---------------- 5 秒采样 ---------------- */

static void cap_win_reset(void)
{
    uint8_t i;

    s_cap.win_n = 0U;
    s_cap.win_err = 0U;
    s_cap.win_norm_max = 0U;
    s_cap.win_anym = 0U;
    for (i = 0U; i < 3U; i++) {
        s_cap.win_min[i] = 0x7FFFFFFF;
        s_cap.win_max[i] = (int32_t)0x80000000;
        s_cap.win_sum[i] = 0;
        s_cap.win_sq[i] = 0;
    }
}

static uint32_t cap_axis_rms(int64_t sq, int64_t sum, uint32_t n)
{
    int64_t mean;
    int64_t var;

    if (n == 0U) {
        return 0U;
    }
    mean = sum / (int64_t)n;
    var = (sq / (int64_t)n) - (mean * mean);
    if (var < 0) {
        var = 0;
    }
    return imu_isqrt64((uint64_t)var);
}

static void cap_add(const int32_t mg[3], uint32_t norm)
{
    uint8_t i;

    for (i = 0U; i < 3U; i++) {
        if (mg[i] < s_cap.win_min[i]) s_cap.win_min[i] = mg[i];
        if (mg[i] > s_cap.win_max[i]) s_cap.win_max[i] = mg[i];
        if (mg[i] < s_cap.min[i])     s_cap.min[i] = mg[i];
        if (mg[i] > s_cap.max[i])     s_cap.max[i] = mg[i];
        s_cap.win_sum[i] += mg[i];
        s_cap.win_sq[i] += (int64_t)mg[i] * mg[i];
        s_cap.sum[i] += mg[i];
        s_cap.sq[i] += (int64_t)mg[i] * mg[i];
    }
    if (norm > s_cap.win_norm_max) s_cap.win_norm_max = norm;
    if (norm > s_cap.norm_max)     s_cap.norm_max = norm;
    s_cap.win_n++;
    s_cap.total_n++;
}

static bool cap_start(uint16_t seconds, bool raw)
{
    uint32_t now;

    if (!s_present && !imu_probe(NULL)) {
        return false;
    }
    if (!s_configured && !imu_configure()) {
        return false;
    }
    if (seconds == 0U) {
        seconds = raw ? 10U : 5U;
    }
    if (seconds > RD91_IMU_CAP_MAX_SEC) {
        seconds = RD91_IMU_CAP_MAX_SEC;
    }

    now = tick_ms();
    s_cap.active       = true;
    s_cap.raw          = raw;
    s_cap.start_ms     = now;
    s_cap.end_ms       = now + (uint32_t)seconds * 1000U;
    s_cap.next_ms      = now;
    s_cap.win_start_ms = now;
    s_cap.sec          = 0U;
    s_cap.total_n      = 0U;
    s_cap.total_err    = 0U;
    s_cap.norm_max     = 0U;
    s_cap.anym_count   = 0U;
    {
        uint8_t i;
        for (i = 0U; i < 3U; i++) {
            s_cap.min[i] = 0x7FFFFFFF;
            s_cap.max[i] = (int32_t)0x80000000;
            s_cap.sum[i] = 0;
            s_cap.sq[i] = 0;
        }
    }
    cap_win_reset();
    s_cap.motion_last = imu_motion_count();
    s_cap.drdy_last = imu_drdy_count();

    if (raw) {
        printf("# raw %us: t_ms,ax_mg,ay_mg,az_mg,|a|_mg (ODR code %u, FS code %u)\r\n",
               (unsigned)seconds, (unsigned)RD91_IMU_ACCEL_ODR_CODE,
               (unsigned)RD91_IMU_ACCEL_FS_CODE);
    } else {
        printf("[imu] capture %us, %u ms/sample (ODR code %u, FS code %u)\r\n",
               (unsigned)seconds, (unsigned)RD91_IMU_CAP_PERIOD_MS,
               (unsigned)RD91_IMU_ACCEL_ODR_CODE, (unsigned)RD91_IMU_ACCEL_FS_CODE);
    }
    return true;
}

bool imu_capture_start(uint16_t seconds)
{
    return cap_start(seconds, false);
}

bool imu_capture_start_raw(uint16_t seconds)
{
    return cap_start(seconds, true);
}

static void cap_print_window(uint32_t now)
{
    uint32_t motion = imu_motion_count();
    uint32_t drdy = imu_drdy_count();

    s_cap.sec++;
    if (s_cap.raw) {
        /* 原始模式不穿插统计行，避免污染 CSV */
        s_cap.total_err += s_cap.win_err;
        s_cap.motion_last = motion;
        s_cap.drdy_last = drdy;
        cap_win_reset();
        return;
    }
    if (s_cap.win_n == 0U) {
        printf("[imu] t=%lus n=0 err=%lu | no sample\r\n",
               (unsigned long)s_cap.sec, (unsigned long)s_cap.win_err);
    } else {
        printf("[imu] t=%lus n=%lu err=%lu | "
               "ax %ld..%ld rms=%lu | ay %ld..%ld rms=%lu | az %ld..%ld rms=%lu | "
               "|a|max=%lu | motion=%lu anym=%lu drdy=%lu\r\n",
               (unsigned long)s_cap.sec,
               (unsigned long)s_cap.win_n, (unsigned long)s_cap.win_err,
               (long)s_cap.win_min[0], (long)s_cap.win_max[0],
               (unsigned long)cap_axis_rms(s_cap.win_sq[0], s_cap.win_sum[0], s_cap.win_n),
               (long)s_cap.win_min[1], (long)s_cap.win_max[1],
               (unsigned long)cap_axis_rms(s_cap.win_sq[1], s_cap.win_sum[1], s_cap.win_n),
               (long)s_cap.win_min[2], (long)s_cap.win_max[2],
               (unsigned long)cap_axis_rms(s_cap.win_sq[2], s_cap.win_sum[2], s_cap.win_n),
               (unsigned long)s_cap.win_norm_max,
               (unsigned long)(motion - s_cap.motion_last),
               (unsigned long)s_cap.win_anym,
               (unsigned long)(drdy - s_cap.drdy_last));
    }
    s_cap.motion_last = motion;
    s_cap.drdy_last = drdy;

    /* 误差按窗口打印；总数另外累计 */
    s_cap.total_err += s_cap.win_err;
    (void)now;
    cap_win_reset();
}

static void cap_print_total(void)
{
    uint8_t anym = imu_any_motion_status() ? 1U : 0U;

    if (s_cap.total_n == 0U) {
        printf("[imu] done: no valid sample, err=%lu anym=%u\r\n",
               (unsigned long)s_cap.total_err, (unsigned)anym);
        return;
    }

    printf("[imu] done %lus n=%lu err=%lu | "
           "ax %ld..%ld rms=%lu | ay %ld..%ld rms=%lu | az %ld..%ld rms=%lu | "
           "|a|max=%lu | motion_total=%lu anym_total=%lu anym_live=%u drdy_total=%lu\r\n",
           (unsigned long)s_cap.sec,
           (unsigned long)s_cap.total_n, (unsigned long)s_cap.total_err,
           (long)s_cap.min[0], (long)s_cap.max[0],
           (unsigned long)cap_axis_rms(s_cap.sq[0], s_cap.sum[0], s_cap.total_n),
           (long)s_cap.min[1], (long)s_cap.max[1],
           (unsigned long)cap_axis_rms(s_cap.sq[1], s_cap.sum[1], s_cap.total_n),
           (long)s_cap.min[2], (long)s_cap.max[2],
           (unsigned long)cap_axis_rms(s_cap.sq[2], s_cap.sum[2], s_cap.total_n),
           (unsigned long)s_cap.norm_max,
           (unsigned long)imu_motion_count(),
           (unsigned long)s_cap.anym_count,
           (unsigned)anym,
           (unsigned long)imu_drdy_count());
}

void imu_capture_poll(void)
{
    uint32_t now;

    if (!s_cap.active) {
        return;
    }
    now = tick_ms();

    if ((int32_t)(now - s_cap.next_ms) >= 0) {
        imu_sample_t s;

        s_cap.next_ms += RD91_IMU_CAP_PERIOD_MS;
        if ((int32_t)(now - s_cap.next_ms) >= 0) {
            s_cap.next_ms = now + RD91_IMU_CAP_PERIOD_MS;   /* 落后时重新对齐 */
        }

        if (imu_read(&s)) {
            int32_t mg[3];
            uint32_t norm;

            mg[0] = imu_raw_to_mg(s.ax);
            mg[1] = imu_raw_to_mg(s.ay);
            mg[2] = imu_raw_to_mg(s.az);
            norm = imu_isqrt64((uint64_t)((int64_t)mg[0] * mg[0] +
                                          (int64_t)mg[1] * mg[1] +
                                          (int64_t)mg[2] * mg[2]));
            cap_add(mg, norm);
            if (s_cap.raw) {
                printf("%lu,%ld,%ld,%ld,%lu\r\n",
                       (unsigned long)(now - s_cap.start_ms),
                       (long)mg[0], (long)mg[1], (long)mg[2],
                       (unsigned long)norm);
            }
            /* 每个样本顺带读一次 STATUS1：AnyMotion 位可能是脉冲/读清，
             * 只在采集结束时读会漏掉。 */
            if (imu_any_motion_status()) {
                s_cap.win_anym++;
                s_cap.anym_count++;
            }
        } else {
            s_cap.win_err++;
        }
    }

    if ((uint32_t)(now - s_cap.win_start_ms) >= 1000U) {
        cap_print_window(now);
        s_cap.win_start_ms = now;
    }

    if ((int32_t)(now - s_cap.end_ms) >= 0) {
        /* 结束前把不足 1 秒的最后一段也打出来 */
        if (s_cap.win_n != 0U || s_cap.win_err != 0U) {
            cap_print_window(now);
        }
        cap_print_total();
        s_cap.active = false;
    }
}

bool imu_capture_active(void)
{
    return s_cap.active;
}
