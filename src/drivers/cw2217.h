/**
 * @file    cw2217.h
 * @brief   CW2217 锂电池电量计（I2C，7-bit 0x64）
 *
 * 原理图 IMB-WB033-CAR01-V1 第 11 页 15.Power CW2217_BMS：
 *   CW2217 挂在 **G452 的 I2C1**（PWR_PB6-I2C1_SCL / PWR_PB7-I2C1_SDA），
 *   INT_N 接 G452，采样电阻 10mΩ；不在 WB033 的 I2C 上。
 *
 * 本驱动不绑定总线：调用方先初始化自己的 I2C（G452 用 PB6/PB7），
 * 再把 bus 传给 cw2217_init()。WB033 台架验证可开
 * RD91_GAUGE_BENCH_WB033=1，用评估板 I2C1 PA1/PA0 飞线。
 *
 * 寄存器：
 *   0x00 VERSION(0xA0)  0x02/03 VCELL(14bit,312.5uV)
 *   0x04/05 SOC         0x06 TEMP(-40+raw/2)
 *   0x08 CONFIG         0x0E/0F CURRENT(有符号，10mΩ)
 *   0xA4/A5 循环次数     0xAB FW_VERSION
 */
#ifndef __CW2217_H__
#define __CW2217_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include "n32wb033_i2c.h"

#define CW2217_ADDR7        0x64U
#define CW2217_ADDR8        (CW2217_ADDR7 << 1)
#define CW2217_VERSION      0xA0U

#define CW2217_REG_VERSION  0x00U
#define CW2217_REG_VCELL_H  0x02U
#define CW2217_REG_VCELL_L  0x03U
#define CW2217_REG_SOC_H    0x04U
#define CW2217_REG_SOC_L    0x05U
#define CW2217_REG_TEMP     0x06U
#define CW2217_REG_CONFIG   0x08U
#define CW2217_REG_CUR_H    0x0EU
#define CW2217_REG_CUR_L    0x0FU
#define CW2217_REG_CYCLES_H 0xA4U
#define CW2217_REG_CYCLES_L 0xA5U
#define CW2217_REG_FW_VER   0xABU

typedef struct
{
    bool     present;
    uint8_t  version;
    uint8_t  fw_version;
    uint16_t voltage_mv;
    int16_t  current_ma;     /* 充电为正，放电为负（10mΩ 采样） */
    uint8_t  soc_pct;        /* 整数百分比 */
    uint16_t soc_centi;      /* 0.01% 单位，0~10000 */
    int16_t  temp_deci_c;    /* 0.1°C 单位 */
    uint16_t cycles;
} cw2217_data_t;

/* 绑定总线并探测 VERSION；成功后会执行 wake 序列 */
bool cw2217_init(I2C_Module *bus);
bool cw2217_present(void);

/* CONFIG 0x08：0x30 退出 shutdown，0x00 重启进入 active */
bool cw2217_wake(void);
/* 0xF0 -> 0x30 -> 0x00 */
bool cw2217_reset(void);

bool cw2217_read_reg(uint8_t reg, uint8_t *val);
bool cw2217_write_reg(uint8_t reg, uint8_t val);

bool cw2217_read_voltage_mv(uint16_t *mv);
bool cw2217_read_current_ma(int16_t *ma);
bool cw2217_read_soc(uint8_t *pct, uint16_t *centi);
bool cw2217_read_temp_deci(int16_t *deci_c);
bool cw2217_read_cycles(uint16_t *cycles);
bool cw2217_read_all(cw2217_data_t *data);

/* 扫描总线并打印有应答的 7-bit 地址 */
void cw2217_scan(I2C_Module *bus);

#if RD91_GAUGE_BENCH_WB033
/* 仅台架：把评估板 I2C1 配到 PA1(SCL)/PA0(SDA)，返回 I2C1 */
I2C_Module *cw2217_bus_init_wb033_eval(void);
#endif

#ifdef __cplusplus
}
#endif
#endif /* __CW2217_H__ */
