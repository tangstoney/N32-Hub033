/**
 * @file    board_hub.c
 * @brief   RD91 Hub WB033 板级 GPIO（按 IMB-WB033-CAR01-V1 原理图）
 */
#include <stddef.h>
#include "board_hub.h"
#include "tick.h"

typedef struct
{
    GPIO_Module *port;
    uint16_t     pin;
} hub_pin_t;

static const hub_pin_t s_pwr_pins[BOARD_PWR_COUNT] =
{
    { BOARD_PWR_24G_PORT,  BOARD_PWR_24G_PIN  },
    { BOARD_PWR_PA_PORT,   BOARD_PWR_PA_PIN   },
    { BOARD_PWR_CODE_PORT, BOARD_PWR_CODE_PIN },
    { BOARD_PWR_IMU_PORT,  BOARD_PWR_IMU_PIN  },
    { BOARD_PWR_LCD_PORT,  BOARD_PWR_LCD_PIN  },
    { BOARD_PWR_LED_PORT,  BOARD_PWR_LED_PIN  },
};

static const char *const s_pwr_names[BOARD_PWR_COUNT] =
{
    "24g", "pa", "code", "imu", "lcd", "led"
};

static bool s_pwr_state[BOARD_PWR_COUNT];
static bool s_g452_boot0;
static bool s_g452_nrst_asserted;

static void gpio_out_init(GPIO_Module *port, uint16_t pin, bool level)
{
    GPIO_InitType init;

    /* 先把 ODR 写好，再切输出，避免上电毛刺 */
    if (level) {
        GPIO_SetBits(port, pin);
    } else {
        GPIO_ResetBits(port, pin);
    }

    GPIO_InitStruct(&init);
    init.Pin          = pin;
    init.GPIO_Mode    = GPIO_MODE_OUTPUT_PP;
    init.GPIO_Pull    = GPIO_NO_PULL;
    init.GPIO_Current = GPIO_DS_2MA;
    GPIO_InitPeripheral(port, &init);

    if (level) {
        GPIO_SetBits(port, pin);
    } else {
        GPIO_ResetBits(port, pin);
    }
}

static void gpio_in_pullup_init(GPIO_Module *port, uint16_t pin)
{
    GPIO_InitType init;

    GPIO_InitStruct(&init);
    init.Pin       = pin;
    init.GPIO_Mode = GPIO_MODE_INPUT;
    init.GPIO_Pull = GPIO_PULL_UP;
    GPIO_InitPeripheral(port, &init);
}

static void pwr_write(board_pwr_rail_t rail, bool on)
{
    bool level;

    if (rail >= BOARD_PWR_COUNT) {
        return;
    }
    s_pwr_state[rail] = on;
    level = (BOARD_PWR_ON_LEVEL != 0) ? on : !on;
    if (level) {
        GPIO_SetBits(s_pwr_pins[rail].port, s_pwr_pins[rail].pin);
    } else {
        GPIO_ResetBits(s_pwr_pins[rail].port, s_pwr_pins[rail].pin);
    }
}

void board_hub_init(void)
{
    uint8_t i;

    RCC_EnableAPB2PeriphClk(RCC_APB2_PERIPH_GPIOA |
                            RCC_APB2_PERIPH_GPIOB |
                            RCC_APB2_PERIPH_GPIOC, ENABLE);

    /* 电源全部先关（外部下拉保证关断） */
    for (i = 0U; i < BOARD_PWR_COUNT; i++) {
        pwr_write((board_pwr_rail_t)i, false);
        gpio_out_init(s_pwr_pins[i].port, s_pwr_pins[i].pin,
                      BOARD_PWR_ON_LEVEL == 0);   /* off level */
    }

    /* 报警灯先灭 */
    gpio_out_init(BOARD_ALM_RED_PORT, BOARD_ALM_RED_PIN, false);
    gpio_out_init(BOARD_ALM_BLUE_PORT, BOARD_ALM_BLUE_PIN, false);

    /* G452 先保持复位：BOOT0=0，NRST=0 */
    s_g452_boot0 = (BOARD_G452_BOOT0_RUN_LEVEL != 0);
    s_g452_nrst_asserted = true;
    gpio_out_init(BOARD_G452_BOOT0_PORT, BOARD_G452_BOOT0_PIN,
                  BOARD_G452_BOOT0_RUN_LEVEL != 0);
    gpio_out_init(BOARD_G452_NRST_PORT, BOARD_G452_NRST_PIN, false);

    /* 按键输入（板上已有 4.7k 上拉，这里再开内部上拉） */
    gpio_in_pullup_init(BOARD_BTN_RESET_PORT, BOARD_BTN_RESET_PIN);
    gpio_in_pullup_init(BOARD_BTN_PAIR_PORT, BOARD_BTN_PAIR_PIN);
}

void board_hub_power(board_pwr_rail_t rail, bool on)
{
    pwr_write(rail, on);
}

void board_hub_power_all(bool on)
{
    uint8_t i;

    for (i = 0U; i < BOARD_PWR_COUNT; i++) {
        pwr_write((board_pwr_rail_t)i, on);
    }
}

bool board_hub_power_state(board_pwr_rail_t rail)
{
    if (rail >= BOARD_PWR_COUNT) {
        return false;
    }
    return s_pwr_state[rail];
}

const char *board_hub_pwr_name(board_pwr_rail_t rail)
{
    if (rail >= BOARD_PWR_COUNT) {
        return "?";
    }
    return s_pwr_names[rail];
}

void board_hub_g452_boot0(bool high)
{
    s_g452_boot0 = high;
    if (high) {
        GPIO_SetBits(BOARD_G452_BOOT0_PORT, BOARD_G452_BOOT0_PIN);
    } else {
        GPIO_ResetBits(BOARD_G452_BOOT0_PORT, BOARD_G452_BOOT0_PIN);
    }
}

void board_hub_g452_reset(bool asserted)
{
    s_g452_nrst_asserted = asserted;
    if (asserted) {
        GPIO_ResetBits(BOARD_G452_NRST_PORT, BOARD_G452_NRST_PIN);
    } else {
        GPIO_SetBits(BOARD_G452_NRST_PORT, BOARD_G452_NRST_PIN);
    }
}

void board_hub_g452_state(bool *boot0_high, bool *nrst_asserted)
{
    if (boot0_high != NULL) {
        *boot0_high = s_g452_boot0;
    }
    if (nrst_asserted != NULL) {
        *nrst_asserted = s_g452_nrst_asserted;
    }
}

void board_hub_g452_reset_pulse(void)
{
    board_hub_g452_reset(true);
    tick_delay_ms(20U);
    board_hub_g452_reset(false);
    tick_delay_ms(20U);
}

void board_hub_alarm_red(bool on)
{
    if (on == (BOARD_ALM_ON_LEVEL != 0)) {
        GPIO_SetBits(BOARD_ALM_RED_PORT, BOARD_ALM_RED_PIN);
    } else {
        GPIO_ResetBits(BOARD_ALM_RED_PORT, BOARD_ALM_RED_PIN);
    }
}

void board_hub_alarm_blue(bool on)
{
    if (on == (BOARD_ALM_ON_LEVEL != 0)) {
        GPIO_SetBits(BOARD_ALM_BLUE_PORT, BOARD_ALM_BLUE_PIN);
    } else {
        GPIO_ResetBits(BOARD_ALM_BLUE_PORT, BOARD_ALM_BLUE_PIN);
    }
}

void board_hub_alarm_led(bool red, bool blue)
{
    board_hub_alarm_red(red);
    board_hub_alarm_blue(blue);
}

bool board_hub_button_reset(void)
{
    return GPIO_ReadInputDataBit(BOARD_BTN_RESET_PORT,
                                 BOARD_BTN_RESET_PIN) == RESET;
}

bool board_hub_button_pair(void)
{
    return GPIO_ReadInputDataBit(BOARD_BTN_PAIR_PORT,
                                 BOARD_BTN_PAIR_PIN) == RESET;
}
