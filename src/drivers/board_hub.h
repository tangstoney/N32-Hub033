/**
 * @file    board_hub.h
 * @brief   RD91 Hub WB033 板级定义（IMB-WB033-CAR01-V1）
 *
 * 依据：原理图 IMB-WB033-CAR01-V1-SCH-20261128.pdf，第 6 页 10.MCU-WB033。
 *
 * WB033 在 Hub 板上只负责：
 *   - BLE 协议栈 / 对外广播
 *   - 与 G452 的片间 USART2（PB4/PB5）
 *   - 各路外设电源使能（24G/PA/CODE/IMU/LCD/LED）
 *   - 报警灯（ALM_RED/ALM_BLUE）
 *   - G452 的 BOOT0/NRST 控制
 *   - 复位/蓝牙配对按键输入
 *
 * 雷达/语音/段码屏/IMU/充电/库伦计都在 G452 侧，不接 WB033：
 *   - IMU：G452 I2C2 PA4/PA5
 *   - 充电 SGM41512 + 库伦计 CW2217：G452 I2C1 PB6/PB7
 *   - 雷达 24G：G452（WB033 只给 24G_PWREN）
 *   - 语音/段码屏：G452（WB033 只给 PA_PWREN/CODE_PWREN/LCD_PWREN）
 *
 * 保留引脚（不要复用）：
 *   PA4/PA5  = SWD
 *   PB6/PB7  = 调试 USART1（log.c 固定）
 *   PB8/PB9  = 32.768kHz 晶振
 */
#ifndef __BOARD_HUB_H__
#define __BOARD_HUB_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#include "n32wb033.h"
#include "n32wb033_gpio.h"
#include "n32wb033_rcc.h"

/* 电源使能：LPW5210B5F EN，外部 4.7k 下拉，高电平开 */
#define BOARD_PWR_ON_LEVEL          1

/* 报警灯：J7 灯板接口，默认高电平亮；若实测相反改这里 */
#define BOARD_ALM_ON_LEVEL          1

/* G452 控制电平：BOOT0 低=正常启动；NRST 高=释放运行，低=复位 */
#define BOARD_G452_BOOT0_RUN_LEVEL  0
#define BOARD_G452_NRST_RUN_LEVEL   1

/* ---------------- G452 BOOT0 / NRST（WB033 输出） -------------------- */
#define BOARD_G452_BOOT0_PORT       GPIOA
#define BOARD_G452_BOOT0_PIN        GPIO_PIN_2
#define BOARD_G452_NRST_PORT        GPIOA
#define BOARD_G452_NRST_PIN         GPIO_PIN_3

/* ---------------- 按键（外部 4.7k 上拉，按下接地） ------------------ */
/* 复位按键（恢复出厂设置） */
#define BOARD_BTN_RESET_PORT        GPIOB
#define BOARD_BTN_RESET_PIN         GPIO_PIN_0
/* 蓝牙配对按键 */
#define BOARD_BTN_PAIR_PORT         GPIOB
#define BOARD_BTN_PAIR_PIN          GPIO_PIN_10

/* ---------------- 报警灯（J7 灯板） --------------------------------- */
#define BOARD_ALM_RED_PORT          GPIOA
#define BOARD_ALM_RED_PIN           GPIO_PIN_6
#define BOARD_ALM_BLUE_PORT         GPIOC
#define BOARD_ALM_BLUE_PIN          GPIO_PIN_11

/* ---------------- 电源使能（LPW5210B5F EN，高有效） ----------------- */
#define BOARD_PWR_24G_PORT          GPIOB
#define BOARD_PWR_24G_PIN           GPIO_PIN_1
#define BOARD_PWR_PA_PORT           GPIOB
#define BOARD_PWR_PA_PIN            GPIO_PIN_2
#define BOARD_PWR_CODE_PORT         GPIOB
#define BOARD_PWR_CODE_PIN          GPIO_PIN_3
#define BOARD_PWR_LCD_PORT          GPIOB
#define BOARD_PWR_LCD_PIN           GPIO_PIN_11
#define BOARD_PWR_LED_PORT          GPIOB
#define BOARD_PWR_LED_PIN           GPIO_PIN_12
#define BOARD_PWR_IMU_PORT          GPIOB
#define BOARD_PWR_IMU_PIN           GPIO_PIN_13

/* ---------------- 片间 USART2：WB033 PB4(TX) / PB5(RX)，AF3 ---------- */
#define BOARD_LINK_USART            USART2
#define BOARD_LINK_CLK              RCC_APB1_PERIPH_USART2
#define BOARD_LINK_PORT             GPIOB
#define BOARD_LINK_GPIO_CLK         RCC_APB2_PERIPH_GPIOB
#define BOARD_LINK_TX_PIN           GPIO_PIN_4
#define BOARD_LINK_RX_PIN           GPIO_PIN_5
#define BOARD_LINK_AF               GPIO_AF3

/* ---------------- 调试 USART1：PB6(TX)/PB7(RX)，由 bsp/log.c 固定 ----- */
/* SWD：PA4/PA5；32.768kHz：PB8/PB9。均不要在本文件重复配置。 */

typedef enum
{
    BOARD_PWR_24G = 0,   /* 5V 雷达 */
    BOARD_PWR_PA,        /* 5V 功放 */
    BOARD_PWR_CODE,      /* 3.3V 语音编解码 */
    BOARD_PWR_IMU,       /* 3.3V IMU */
    BOARD_PWR_LCD,       /* 3.3V 段码屏 */
    BOARD_PWR_LED,       /* 3.3V 报警灯板 */
    BOARD_PWR_COUNT
} board_pwr_rail_t;

/* 初始化全部 Hub 板 GPIO（默认全部电源关、报警灯灭、G452 复位保持） */
void board_hub_init(void);

/* 单路/全部电源使能 */
void board_hub_power(board_pwr_rail_t rail, bool on);
void board_hub_power_all(bool on);
bool board_hub_power_state(board_pwr_rail_t rail);
const char *board_hub_pwr_name(board_pwr_rail_t rail);

/* G452 控制 */
void board_hub_g452_boot0(bool high);
void board_hub_g452_reset(bool asserted);   /* true = 拉低 NRST 复位 */
void board_hub_g452_reset_pulse(void);      /* 20ms 低 -> 释放 */
void board_hub_g452_state(bool *boot0_high, bool *nrst_asserted);

/* 报警灯 */
void board_hub_alarm_red(bool on);
void board_hub_alarm_blue(bool on);
void board_hub_alarm_led(bool red, bool blue);

/* 按键：true = 按下（低电平） */
bool board_hub_button_reset(void);
bool board_hub_button_pair(void);

#ifdef __cplusplus
}
#endif
#endif /* __BOARD_HUB_H__ */
