/**
 * @file    main.c
 * @brief   rd91_hub033 单片 bring-up 主循环
 *
 * 阶段目标（对应 docs/033-单片bring-up-引脚与任务.md）：
 *   B01 编译+烧写+点灯   -> 上电 LED1 快闪 3 次后常亮
 *   B02 UART printf      -> 串口 115200 有 banner 和 "> " 提示符
 *   B04 按键             -> help 里的 key 命令
 *   B06 雷达             -> radar / radar watch
 *   B07 语音             -> voice play/stop/loop/idx
 *   B08 段码屏           -> lcd test / lcd all
 *   B05 IMU              -> 未到货，imu 命令返回 not found
 *
 * 本轮不含 BLE：B03 用 master_slave_relay 的 GCC 工程单独验证。
 */
#include <stdio.h>
#include <stdbool.h>

#include "board.h"
#include "console.h"
#include "radar.h"
#include "voice.h"
#include "seg_lcd.h"
#include "imu.h"
#include "imu_app.h"
#include "tick.h"
#include "retarget.h"
#include "alarm.h"
#include "charger.h"
#include "ble_app.h"
#include "hub_business.h"
#include "logctl.h"
#include "rwip.h"

#include "log.h"
#include "n32wb033.h"
#include "n32wb033_gpio.h"

int main(void)
{
    uint32_t i;

    /* 1) 节拍最早起，后面所有延时/超时都依赖它 */
    tick_init();

    /* 2) 调试串口 USART1(PB6/PB7)，接 STB 上 U2 的虚拟串口 */
    log_init();
    retarget_init();   /* GCC/newlib: printf -> _write -> fputc -> USART1 */
    tick_delay_ms(100U);

    printf("\r\n\r\n=== rd91_hub033 bring-up (%s %s) ===\r\n", __DATE__, __TIME__);

    /* 3) 板级：LED / 按键 / 背光 */
    board_init();

    /* B01：LED1 闪 3 次，作为"固件跑起来了"的可视证据 */
    for (i = 0U; i < 6U; i++) {
        board_led_toggle();
        tick_delay_ms(120U);
    }
    board_led1(true);

    /* 4) 各模块初始化 */
    radar_init();
    voice_init();
    seg_lcd_init();
    alarm_init();     /* 业务层：雷达条件成立时循环报警 */
    ble_app_init();   /* BLE：N32-Hub + 0xFFE0/FFE1/FFE2 */
    hub_business_init();

    printf("radar: PA2 EXTI(both edges), initial state %s\r\n",
           radar_is_present() ? "present" : "absent");
    printf("voice: USART2 PB4(TX)/PB5(RX) 115200\r\n");
    printf("lcd  : 3xTM1621B PC0..PC5\r\n");

    /* 段码屏上电自检：全显 300ms 再清屏，确认三颗芯片都在 */
    seg_lcd_fill(0x0F);
    tick_delay_ms(300U);
    seg_lcd_fill(0x00);
    board_lcd_backlight(true);

    /* 充电管理 SGM41512：I2C1 PA1/PA0，地址 0x1A。
     * 先初始化充电器，再探测 IMU：charger_init 会做一次总线恢复/重配，
     * 放在 IMU 配置之后会把 IMU 的配置状态打断。 */
#if RD91_BENCH_MODULES
    charger_init();

    {
        uint8_t addr = 0U;
        if (imu_probe(&addr)) {
            printf("imu  : found @0x%02X\r\n", addr);
        } else {
            printf("imu  : not found (module not connected)\r\n");
        }
        imu_app_init();
    }
#else
    printf("imu/chg: bench modules disabled (RD91_BENCH_MODULES=0)\r\n");
#endif

    printf("\r\n");
    console_init();
    console_help();
    printf("> ");

    /* 5) 主循环：只做轮询，不阻塞 */
    for (;;) {
        radar_evt_t evt;

        console_poll();
        voice_poll();
        rwip_schedule();
        ble_app_poll();   /* 处理 BLE 协议栈消息 */
        hub_business_poll();

        evt = radar_poll();
        alarm_on_radar_event(evt);
        alarm_poll();
#if RD91_BENCH_MODULES
        /* 采集期间跳过充电器轮询：模块没接时 charger_poll 每 2s 会复位
         * 共享的 I2C1，导致 IMU 突发读大量失败。 */
        if (!imu_capture_active()) {
#if RD91_CHG_POLL_EN
            charger_poll();
#endif
        }
        imu_app_poll();       /* DRDY 触发冲击/车辆判定 */
        imu_capture_poll();   /* imu cap：非阻塞采样，不打断 BLE */
#endif

        if (evt == RADAR_EVT_PRESENT) {
            if (logctl_enabled()) {
                printf("\r\n[radar] present\r\n> ");
            }
        } else if (evt == RADAR_EVT_ABSENT) {
            if (logctl_enabled()) {
                printf("\r\n[radar] absent\r\n> ");
            }
        }
    }
}
