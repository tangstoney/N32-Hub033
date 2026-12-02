/**
 * @file    cw2217.c
 * @brief   CW2217 电量计驱动（总线由调用方初始化）
 */
#include <stdio.h>
#include "cw2217.h"
#include "tick.h"
#include "n32wb033.h"
#include "n32wb033_gpio.h"
#include "n32wb033_rcc.h"

#define CW_TIMEOUT 0x8000U

static I2C_Module *s_bus;
static uint8_t     s_addr8 = CW2217_ADDR8;
static bool        s_present;

static bool i2c_wait_flag(I2C_Module *bus, uint32_t flag, FlagStatus want)
{
    uint32_t t = CW_TIMEOUT;

    while (I2C_GetFlag(bus, flag) != want) {
        if (--t == 0U) {
            return false;
        }
    }
    return true;
}

static bool i2c_wait_event(I2C_Module *bus, uint32_t event)
{
    uint32_t t = CW_TIMEOUT;

    while (!I2C_CheckEvent(bus, event)) {
        if (--t == 0U) {
            return false;
        }
    }
    return true;
}

bool cw2217_read_reg(uint8_t reg, uint8_t *val)
{
    if (s_bus == NULL || val == NULL) {
        return false;
    }

    if (!i2c_wait_flag(s_bus, I2C_FLAG_BUSY, RESET)) {
        return false;
    }

    I2C_GenerateStart(s_bus, ENABLE);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_MODE_FLAG)) {
        goto fail;
    }

    I2C_SendAddr7bit(s_bus, s_addr8, I2C_DIRECTION_SEND);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_TXMODE_FLAG)) {
        goto fail;
    }

    I2C_SendData(s_bus, reg);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_DATA_SENDED)) {
        goto fail;
    }

    I2C_ConfigAck(s_bus, DISABLE);
    I2C_GenerateStart(s_bus, ENABLE);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_MODE_FLAG)) {
        goto fail;
    }

    I2C_SendAddr7bit(s_bus, s_addr8, I2C_DIRECTION_RECV);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_RXMODE_FLAG)) {
        goto fail;
    }

    (void)s_bus->STS1;   /* 清 ADDR */
    (void)s_bus->STS2;

    I2C_GenerateStop(s_bus, ENABLE);
    if (!i2c_wait_flag(s_bus, I2C_FLAG_RXDATNE, SET)) {
        goto fail;
    }

    *val = (uint8_t)I2C_RecvData(s_bus);
    I2C_ConfigAck(s_bus, ENABLE);
    return true;

fail:
    I2C_GenerateStop(s_bus, ENABLE);
    I2C_ConfigAck(s_bus, ENABLE);
    return false;
}

bool cw2217_write_reg(uint8_t reg, uint8_t val)
{
    if (s_bus == NULL) {
        return false;
    }

    if (!i2c_wait_flag(s_bus, I2C_FLAG_BUSY, RESET)) {
        return false;
    }

    I2C_GenerateStart(s_bus, ENABLE);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_MODE_FLAG)) {
        goto fail;
    }

    I2C_SendAddr7bit(s_bus, s_addr8, I2C_DIRECTION_SEND);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_TXMODE_FLAG)) {
        goto fail;
    }

    I2C_SendData(s_bus, reg);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_DATA_SENDED)) {
        goto fail;
    }

    I2C_SendData(s_bus, val);
    if (!i2c_wait_event(s_bus, I2C_EVT_MASTER_DATA_SENDED)) {
        goto fail;
    }

    I2C_GenerateStop(s_bus, ENABLE);
    tick_delay_ms(2U);
    return true;

fail:
    I2C_GenerateStop(s_bus, ENABLE);
    return false;
}

static bool read_u16(uint8_t reg_h, uint8_t reg_l, uint16_t *v)
{
    uint8_t h = 0U;
    uint8_t l = 0U;

    if (v == NULL) {
        return false;
    }
    if (!cw2217_read_reg(reg_h, &h) || !cw2217_read_reg(reg_l, &l)) {
        return false;
    }
    *v = (uint16_t)(((uint16_t)h << 8) | l);
    return true;
}

bool cw2217_init(I2C_Module *bus)
{
    uint8_t ver = 0U;

    s_bus = bus;
    s_present = false;

    if (s_bus == NULL) {
        return false;
    }

    if (!cw2217_read_reg(CW2217_REG_VERSION, &ver)) {
        return false;
    }

    s_present = (ver == CW2217_VERSION);
    if (s_present) {
        (void)cw2217_wake();
    }
    return s_present;
}

bool cw2217_present(void)
{
    return s_present;
}

bool cw2217_wake(void)
{
    if (!cw2217_write_reg(CW2217_REG_CONFIG, 0x30U)) {
        return false;
    }
    tick_delay_ms(1U);
    if (!cw2217_write_reg(CW2217_REG_CONFIG, 0x00U)) {
        return false;
    }
    tick_delay_ms(1U);
    return true;
}

bool cw2217_reset(void)
{
    if (!cw2217_write_reg(CW2217_REG_CONFIG, 0xF0U)) {
        return false;
    }
    tick_delay_ms(1U);
    if (!cw2217_write_reg(CW2217_REG_CONFIG, 0x30U)) {
        return false;
    }
    tick_delay_ms(1U);
    if (!cw2217_write_reg(CW2217_REG_CONFIG, 0x00U)) {
        return false;
    }
    tick_delay_ms(1U);
    return true;
}

bool cw2217_read_voltage_mv(uint16_t *mv)
{
    uint16_t raw = 0U;

    if (mv == NULL) {
        return false;
    }
    if (!read_u16(CW2217_REG_VCELL_H, CW2217_REG_VCELL_L, &raw)) {
        return false;
    }

    raw &= 0x3FFFU;                       /* 14bit */
    *mv = (uint16_t)(((uint32_t)raw * 5U) / 16U);  /* 312.5uV = 5/16 mV */
    return true;
}

bool cw2217_read_current_ma(int16_t *ma)
{
    uint16_t raw = 0U;
    int32_t  val;

    if (ma == NULL) {
        return false;
    }
    if (!read_u16(CW2217_REG_CUR_H, CW2217_REG_CUR_L, &raw)) {
        return false;
    }

    val = (int32_t)(int16_t)raw;
    /* I(mA) = 52.4 * raw / (32768 * 10mΩ) * 1000 = raw * 655 / 4096 */
    *ma = (int16_t)((val * 655) / 4096);
    return true;
}

bool cw2217_read_soc(uint8_t *pct, uint16_t *centi)
{
    uint16_t raw = 0U;
    uint8_t  hi;
    uint8_t  lo;

    if (!read_u16(CW2217_REG_SOC_H, CW2217_REG_SOC_L, &raw)) {
        return false;
    }
    hi = (uint8_t)(raw >> 8);
    lo = (uint8_t)(raw & 0xFFU);

    if (pct != NULL) {
        *pct = hi;
    }
    if (centi != NULL) {
        *centi = (uint16_t)((uint16_t)hi * 100U + ((uint16_t)lo * 100U) / 256U);
    }
    return true;
}

bool cw2217_read_temp_deci(int16_t *deci_c)
{
    uint8_t raw = 0U;

    if (deci_c == NULL) {
        return false;
    }
    if (!cw2217_read_reg(CW2217_REG_TEMP, &raw)) {
        return false;
    }
    /* TEMP(°C) = -40 + raw/2 -> 0.1°C 单位 */
    *deci_c = (int16_t)(-400 + (int16_t)raw * 5);
    return true;
}

bool cw2217_read_cycles(uint16_t *cycles)
{
    return read_u16(CW2217_REG_CYCLES_H, CW2217_REG_CYCLES_L, cycles);
}

bool cw2217_read_all(cw2217_data_t *data)
{
    bool ok = true;

    if (data == NULL) {
        return false;
    }

    data->present = s_present;
    data->version = 0U;
    data->fw_version = 0U;
    data->voltage_mv = 0U;
    data->current_ma = 0;
    data->soc_pct = 0U;
    data->soc_centi = 0U;
    data->temp_deci_c = 0;
    data->cycles = 0U;

    if (!s_present) {
        return false;
    }

    ok &= cw2217_read_reg(CW2217_REG_VERSION, &data->version);
    ok &= cw2217_read_reg(CW2217_REG_FW_VER, &data->fw_version);
    ok &= cw2217_read_voltage_mv(&data->voltage_mv);
    ok &= cw2217_read_current_ma(&data->current_ma);
    ok &= cw2217_read_soc(&data->soc_pct, &data->soc_centi);
    ok &= cw2217_read_temp_deci(&data->temp_deci_c);
    ok &= cw2217_read_cycles(&data->cycles);
    return ok;
}

static bool i2c_probe(I2C_Module *bus, uint8_t addr8)
{
    uint32_t t;

    if (bus == NULL) {
        return false;
    }

    if (!i2c_wait_flag(bus, I2C_FLAG_BUSY, RESET)) {
        return false;
    }

    I2C_GenerateStart(bus, ENABLE);
    if (!i2c_wait_event(bus, I2C_EVT_MASTER_MODE_FLAG)) {
        return false;
    }

    I2C_SendAddr7bit(bus, addr8, I2C_DIRECTION_SEND);
    t = CW_TIMEOUT;
    while (!I2C_CheckEvent(bus, I2C_EVT_MASTER_TXMODE_FLAG)) {
        if (--t == 0U) {
            I2C_GenerateStop(bus, ENABLE);
            return false;
        }
    }

    I2C_GenerateStop(bus, ENABLE);
    return true;
}

void cw2217_scan(I2C_Module *bus)
{
    uint8_t addr;

    for (addr = 0x03U; addr <= 0x77U; addr++) {
        if (i2c_probe(bus, (uint8_t)(addr << 1))) {
            printf("  i2c: 0x%02X ack\r\n", addr);
        }
    }
}

#if RD91_GAUGE_BENCH_WB033
I2C_Module *cw2217_bus_init_wb033_eval(void)
{
    GPIO_InitType gpio;
    I2C_InitType  i2c;

    RCC_EnableAPB1PeriphClk(RCC_APB1_PERIPH_I2C1, ENABLE);
    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA, ENABLE);

    GPIO_InitStruct(&gpio);
    gpio.GPIO_Mode      = GPIO_MODE_AF_OD;
    gpio.GPIO_Pull      = GPIO_PULL_UP;
    gpio.GPIO_Alternate = GPIO_AF4;
    gpio.GPIO_Current   = GPIO_DS_2MA;

    /* 评估板 I2C1: SCL=PA1, SDA=PA0 */
    gpio.Pin = GPIO_PIN_1;
    GPIO_InitPeripheral(GPIOA, &gpio);
    gpio.Pin = GPIO_PIN_0;
    GPIO_InitPeripheral(GPIOA, &gpio);

    I2C_DeInit(I2C1);
    I2C_InitStruct(&i2c);
    i2c.BusMode     = I2C_BUSMODE_I2C;
    i2c.FmDutyCycle = I2C_FMDUTYCYCLE_2;
    i2c.OwnAddr1    = 0x30U;
    i2c.AckEnable   = I2C_ACKEN;
    i2c.AddrMode    = I2C_ADDR_MODE_7BIT;
    i2c.ClkSpeed    = 400000U;
    I2C_Init(I2C1, &i2c);
    I2C_Enable(I2C1, ENABLE);

    return I2C1;
}
#endif
