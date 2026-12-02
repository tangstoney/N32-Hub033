/**
 * @file    main_hub.c
 * @brief   RD91 Hub WB033 固件主循环（真实 Hub 板 IMB-WB033-CAR01-V1）
 *
 * 与 STB 评估板 bring-up 的区别：
 *   - WB033 不接雷达/语音/段码屏/IMU/充电/库伦计（都在 G452 侧）
 *   - WB033 负责 BLE、片间 USART2、各路电源使能、报警灯、G452 BOOT0/NRST
 *   - 构建时 BOARD=hub（默认）；BOARD=stb 仍可编评估板旧固件
 */
#include <stdio.h>
#include <stdbool.h>

#include "board_hub.h"
#include "console_hub.h"
#include "hub_link.h"
#include "ble_app.h"
#include "hub_business.h"
#include "tick.h"
#include "retarget.h"
#include "logctl.h"
#include "rwip.h"
#include "log.h"
#include "n32wb033.h"

static void boot_indicate(void)
{
    uint8_t i;

    /* 报警灯板电源先开，再闪红灯 3 次 */
    board_hub_power(BOARD_PWR_LED, true);
    for (i = 0U; i < 6U; i++) {
        board_hub_alarm_red((i & 1U) == 0U);
        tick_delay_ms(120U);
    }
    board_hub_alarm_red(false);
}

static void button_poll(void)
{
    static bool last_reset;
    static bool last_pair;
    static bool pair_hold_done;
    static uint32_t pair_press_ms;
    static uint32_t last_tick;
    bool now_reset = board_hub_button_reset();
    bool now_pair = board_hub_button_pair();

    if ((uint32_t)(tick_ms() - last_tick) < 20U) {
        return;
    }
    last_tick = tick_ms();

    if (now_reset && !last_reset) {
        printf("\r\n[btn] RESET pressed\r\n> ");
        /* 复位按键语义：给 G452 一个复位脉冲；BLE 侧后续再发事件 */
        board_hub_g452_reset_pulse();
    }

    if (now_pair && !last_pair) {
        pair_press_ms = tick_ms();
        pair_hold_done = false;
        printf("\r\n[btn] PAIR pressed, hold 2s to pair\r\n> ");
    }
    if (now_pair && !pair_hold_done &&
        (uint32_t)(tick_ms() - pair_press_ms) >= 2000U) {
        pair_hold_done = true;
        printf("\r\n[btn] PAIR long press\r\n> ");
        hub_business_pair();
    }

    last_reset = now_reset;
    last_pair = now_pair;
}

int main(void)
{
    tick_init();
    log_init();
    retarget_init();
    tick_delay_ms(100U);

    printf("\r\n\r\n=== RD91 Hub WB033 (IMB-WB033-CAR01-V1) %s %s ===\r\n",
           __DATE__, __TIME__);

    board_hub_init();

    /* 先给外设电源，稳定后再释放 G452 */
    board_hub_power_all(true);
    tick_delay_ms(20U);
    board_hub_g452_boot0(false);
    board_hub_g452_reset_pulse();

    boot_indicate();

    hub_link_init();
    ble_app_init();
    hub_business_init();

    console_hub_init();
    console_hub_help();
    printf("> ");

    for (;;) {
        console_hub_poll();
        button_poll();
        rwip_schedule();
        ble_app_poll();
        hub_business_poll();
    }
}
