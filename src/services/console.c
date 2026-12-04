/**
 * @file    console.c
 * @brief   串口命令行实现
 *
 * 轮询 USART1（非中断）读字符：bring-up 阶段数据量极小，
 * 轮询不会影响 BLE 时序，也避免与语音的 USART2 中断混在一起。
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "console.h"
#include "board.h"
#include "radar.h"
#include "voice.h"
#include "seg_lcd.h"
#include "imu.h"
#include "imu_app.h"
#include "tick.h"
#include "alarm.h"
#include "charger.h"
#include "apr_proto.h"
#include "rd91_dp.h"
#include "hub_business.h"
#include "fob_central.h"
#include "ble_app.h"
#include "logctl.h"
#include "n32wb033.h"
#include "n32wb033_usart.h"

#define CONSOLE_USART   USART1
#define LINE_MAX        64U

static char s_line[LINE_MAX];
static uint8_t s_len;

void console_init(void)
{
    s_len = 0U;
    s_line[0] = '\0';
}

void console_help(void)
{
    printf("\r\n========== rd91_hub033 bring-up ==========\r\n");
    printf(" help              - this list\r\n");
    printf(" ver               - version / tick\r\n");
    printf(" led <1|2> <on|off|toggle>\r\n");
    printf(" leds              - LED state\r\n");
    printf(" key               - read key levels\r\n");
    printf(" radar             - radar state + edge count\r\n");
    printf(" radar watch       - watch for 10s\r\n");
    printf(" voice play <idx>  - play track\r\n");
    printf(" voice stop        - stop\r\n");
    printf(" voice loop <idx|off> - loop track / loop off\r\n");
    printf(" voice vol <0-31>  - volume\r\n");
    printf(" voice idx         - query current track\r\n");
    printf(" voice stat        - frame / error counters\r\n");
    printf(" voice count       - query flash audio count\r\n");
    printf(" lcd fill <0-F>    - fill all segments\r\n");
    printf(" lcd all           - all on\r\n");
    printf(" lcd clear         - clear\r\n");
    printf(" lcd num <chip> <digit>\r\n");
    printf(" lcd test          - segment self-test\r\n");
    printf(" blk <on|off>      - backlight\r\n");
    printf(" imu               - probe IMU, print config result\r\n");
    printf(" imu read          - read one 6-axis sample\r\n");
    printf(" imu cap [sec]     - 5s capture (non-blocking), per-second stats\r\n");
    printf(" imu sim           - simulate one impact event (intrusion test)\r\n");
    printf(" imu algo          - shock detector state / last |a|\r\n");
    printf(" imu raw [sec]     - stream CSV t_ms,ax,ay,az,|a| (100Hz)\r\n");
    printf(" imu dump          - read back CTRL/CAL registers\r\n");
    printf(" imu int           - motion(PB13) level/count + AnyMotion status\r\n");
    printf(" alarm             - show alarm state\r\n");
    printf(" alarm on|off      - arm / disarm (same as arm on|off)\r\n");
    printf(" alarm smoke on|off - simulate smoke input\r\n");
    printf(" alarm panic on|off - simulate remote panic\r\n");
    printf(" chg               - charger status + key regs\r\n");
    printf(" chg int           - SGM41512 INT on PC11 (low=asserted)\r\n");
    printf(" chg off|on        - disable/enable charging (REG01 bit4)\r\n");
    printf(" chg hiz <0|1>     - input HIZ (REG00 bit7)\r\n");
    printf(" chg all           - dump REG00..0B\r\n");
    printf(" chg init          - re-init/config SGM41512\r\n");
    printf(" chg reg <hex>     - read one register\r\n");
    printf(" chg scan          - scan I2C1 bus\r\n");
    printf(" chg set <hex> <hex> - write one register\r\n");
    printf(" chg cur <mA>      - set charge current (nearest code)\r\n");
    printf(" chg in <mA>       - set input current limit\r\n");
    printf(" apr                - APR state (debug0)\r\n");
    printf(" apr cmd0           - print A6 packets for cmd0\r\n");
    printf(" apr cmd2/cmd3      - print A6 packets for debug secret\r\n");
    printf(" apr read           - print cmd4 read-all frame\r\n");
    printf(" apr write arm 0|1  - print cmd5 write frame\r\n");
    printf(" apr write alarm 1|2 - phone manual alarm / mute frame\r\n");
    printf(" apr report         - send cmd6 current DP report\r\n");
    printf(" apr evt panic|smoke|shock|tamper - send cmd6 event\r\n");
    printf(" fob btn <1..5>     - 1 arm 2 disarm 3 alarm 4 mute 5 pair\r\n");
    printf(" fob                - Fob/Smoke session rx/tx status\r\n");
    printf(" auth <0|1>         - force auth_mode\r\n");
    printf(" fog <0|1>          - fog_cmd\r\n");
    printf(" impact             - simulate IMU impact\r\n");
    printf(" pair               - open pairing window\r\n");
    printf(" ble               - BLE adv/conn state\r\n");
    printf(" ble max <m> <s>   - runtime role split (m+s<=6)\r\n");
    printf(" dp                - dump all DP values\r\n");
    printf(" dp set <name> <v> - simulate a DP value\r\n");


    printf(" log <on|off>      - async sensor/voice logs\r\n");
    printf("=========================================\r\n");
}

static int arg_int(const char *s, int def)
{
    if (s == NULL || *s == '\0') {
        return def;
    }
    return atoi(s);
}

static void cmd_led(char *a1, char *a2)
{
    int idx = arg_int(a1, 1);

    if (idx == 1) {
        if (a2 == NULL || strcmp(a2, "toggle") == 0) {
            board_led_toggle();
        } else if (strcmp(a2, "on") == 0) {
            board_led1(true);
        } else {
            board_led1(false);
        }
    } else {
        if (a2 == NULL || strcmp(a2, "toggle") == 0) {
            static bool st;
            st = !st;
            board_led2(st);
        } else if (strcmp(a2, "on") == 0) {
            board_led2(true);
        } else {
            board_led2(false);
        }
    }
}

static void cmd_lcd(char *a1, char *a2, char *a3)
{
    if (a1 == NULL) {
        printf("lcd: need an argument, see help\r\n");
        return;
    }

    if (strcmp(a1, "fill") == 0) {
        int v = (int)strtol(a2 ? a2 : "0", NULL, 16);
        seg_lcd_fill((uint8_t)(v & 0x0F));
        printf("lcd: fill 0x%X\r\n", v & 0x0F);
    } else if (strcmp(a1, "all") == 0) {
        seg_lcd_fill(0x0F);
        printf("lcd: all on\r\n");
    } else if (strcmp(a1, "clear") == 0) {
        seg_lcd_fill(0x00);
        printf("lcd: clear\r\n");
    } else if (strcmp(a1, "flush") == 0) {
        seg_lcd_flush();
        printf("lcd: flush\r\n");
    } else if (strcmp(a1, "num") == 0) {
        int chip = arg_int(a2, 0);
        int digit = arg_int(a3, 0);
        seg_lcd_put_digit(chip, 0, digit);
        seg_lcd_flush();
        printf("lcd: chip%d digit1 = %d\r\n", chip, digit);
    } else if (strcmp(a1, "test") == 0) {
        int chip;
        printf("lcd: per-chip self-test (all on -> clear)\r\n");
        for (chip = 0; chip < SEG_LCD_CHIP_CNT; chip++) {
            printf("  chip%d ...\r\n", chip);
            seg_lcd_fill(0x00);
            seg_lcd_fill_chip(chip, 0x0F);
            seg_lcd_flush();
            tick_delay_ms(800);
        }
        seg_lcd_fill(0x00);
        printf("lcd: self-test done\r\n");
    } else {
        printf("lcd: unknown subcommand %s\r\n", a1);
    }
}

static const char *voice_ret_str(voice_ret_t ret)
{
    switch (ret) {
    case VOICE_OK:          return "sent";
    case VOICE_ERR_ARG:     return "ERR_ARG";
    case VOICE_ERR_BUSY:    return "ERR_BUSY(250ms)";
    case VOICE_ERR_TIMEOUT: return "ERR_TIMEOUT";
    default:                return "ERR_UNKNOWN";
    }
}

static void cmd_voice(char *a1, char *a2)
{
    voice_ret_t ret;

    if (a1 == NULL) {
        printf("voice: need a subcommand, see help\r\n");
        return;
    }

    if (strcmp(a1, "play") == 0) {
        int idx = arg_int(a2, 8);
        ret = voice_play((uint16_t)idx);
        printf("voice: play %d -> %s\r\n", idx, voice_ret_str(ret));
    } else if (strcmp(a1, "stop") == 0) {
        ret = voice_stop();
        printf("voice: stop -> %s\r\n", voice_ret_str(ret));
    } else if (strcmp(a1, "loop") == 0) {
        if (a2 != NULL && strcmp(a2, "off") == 0) {
            ret = voice_loop_off();
            printf("voice: loop off -> %s\r\n", voice_ret_str(ret));
        } else {
            int idx = arg_int(a2, 8);
            ret = voice_loop((uint16_t)idx);
            printf("voice: loop %d -> %s\r\n", idx, voice_ret_str(ret));
        }
    } else if (strcmp(a1, "vol") == 0) {
        int vol = arg_int(a2, 20);
        ret = voice_set_volume((uint8_t)vol);
        printf("voice: vol %d -> %s\r\n", vol, voice_ret_str(ret));
    } else if (strcmp(a1, "idx") == 0) {
        uint16_t idx = 0U;
        ret = voice_query_index(&idx, 500U);
        if (ret == VOICE_OK) {
            printf("voice: current index = %u\r\n", idx);
        } else {
            printf("voice: query failed (%s)\r\n", voice_ret_str(ret));
        }
    } else if (strcmp(a1, "count") == 0) {
        uint16_t cnt = 0U;
        ret = voice_query_count(&cnt, 500U);
        if (ret == VOICE_OK) {
            printf("voice: audio count = %u\r\n", cnt);
        } else {
            printf("voice: count query failed (%s)\r\n", voice_ret_str(ret));
        }
    } else if (strcmp(a1, "stat") == 0) {
        printf("voice: good frames %lu, bad frames %lu\r\n",
               (unsigned long)voice_frame_count(),
               (unsigned long)voice_error_count());
    } else {
        printf("voice: unknown subcommand %s\r\n", a1);
    }
}

static void cmd_radar(char *a1)
{
    if (a1 != NULL && strcmp(a1, "watch") == 0) {
        uint32_t start = tick_ms();
        bool last = radar_is_present();

        printf("radar: watching 10s (wait for END)\r\n");
        while (!tick_elapsed(start, 10000U)) {
            radar_evt_t e = radar_poll();
            if (e == RADAR_EVT_PRESENT) {
                printf("  [%lu ms] present\r\n", (unsigned long)tick_ms());
            } else if (e == RADAR_EVT_ABSENT) {
                printf("  [%lu ms] absent\r\n", (unsigned long)tick_ms());
            }
            tick_delay_ms(10U);
        }
        printf("radar: END, last state %s\r\n", last ? "present" : "absent");
        return;
    }

    (void)radar_poll();   /* 先把挂起的边沿消费掉 */
    printf("radar: now %s, edge count %lu\r\n",
           radar_is_present() ? "present" : "absent",
           (unsigned long)radar_edge_count());
}

static void cmd_alarm(char *a1, char *a2)
{
    if (a1 == NULL) {
        printf("alarm: armed=%d radar=%s alarming=%d\r\n",
               alarm_is_armed() ? 1 : 0,
               radar_is_present() ? "present" : "absent",
               alarm_is_alarming() ? 1 : 0);
        return;
    }

    if (strcmp(a1, "on") == 0) {
        alarm_set_armed(true);
    } else if (strcmp(a1, "off") == 0) {
        alarm_set_armed(false);
    } else if (strcmp(a1, "smoke") == 0) {
        alarm_set_smoke(a2 != NULL && strcmp(a2, "on") == 0);
    } else if (strcmp(a1, "panic") == 0) {
        alarm_set_panic(a2 != NULL && strcmp(a2, "on") == 0);
    } else {
        printf("alarm: unknown subcommand %s\r\n", a1);
    }
}

static void cmd_charger(char *a1, char *a2, char *a3)
{
    if (a1 == NULL) {
        charger_dump();
        return;
    }

    if (strcmp(a1, "int") == 0) {
        printf("chg: INT asserted=%d count=%lu edges=%lu (PC11, low=asserted)\r\n",
               charger_int_asserted() ? 1 : 0,
               (unsigned long)charger_int_count(),
               (unsigned long)charger_int_edges());
        return;
    }

    if (strcmp(a1, "off") == 0) {
        printf("chg: charging off %s\r\n", charger_set_charge_enable(false) ? "ok" : "failed");
        return;
    }

    if (strcmp(a1, "on") == 0) {
        printf("chg: charging on %s\r\n", charger_set_charge_enable(true) ? "ok" : "failed");
        return;
    }

    if (strcmp(a1, "hiz") == 0) {
        bool on = (arg_int(a2, 0) != 0);

        printf("chg: HIZ %s %s\r\n", on ? "on" : "off",
               charger_set_hiz(on) ? "ok" : "failed");
        return;
    }

    if (strcmp(a1, "all") == 0) {
        charger_dump_all();
        return;
    }

    if (strcmp(a1, "init") == 0) {
        printf("chg: init %s\r\n", charger_init() ? "ok" : "failed (no ACK)");
        return;
    }

    if (strcmp(a1, "scan") == 0) {
        charger_scan();
        return;
    }

    if (strcmp(a1, "cur") == 0) {
        if (a2 == NULL) {
            printf("chg: ICHG = %u mA\r\n", (unsigned)charger_get_charge_current_ma());
        } else {
            uint16_t actual = 0U;
            int ma = atoi(a2);

            if (ma < 0) {
                ma = 0;
            }
            if (charger_set_charge_current_ma((uint16_t)ma, &actual)) {
                printf("chg: ICHG %d mA -> nearest %u mA\r\n", ma, (unsigned)actual);
            } else {
                printf("chg: set ICHG failed\r\n");
            }
        }
        return;
    }

    if (strcmp(a1, "in") == 0) {
        if (a2 == NULL) {
            printf("chg: IINDPM = %u mA\r\n", (unsigned)charger_get_input_current_ma());
        } else {
            uint16_t actual = 0U;
            int ma = atoi(a2);

            if (ma < 0) {
                ma = 0;
            }
            if (charger_set_input_current_ma((uint16_t)ma, &actual)) {
                printf("chg: IINDPM %d mA -> nearest %u mA\r\n", ma, (unsigned)actual);
            } else {
                printf("chg: set IINDPM failed\r\n");
            }
        }
        return;
    }

    if (strcmp(a1, "reg") == 0) {
        long reg = strtol(a2 ? a2 : "0", NULL, 0);
        uint8_t v = 0U;

        if (reg >= 0 && reg <= 0xFF && charger_read_reg((uint8_t)reg, &v)) {
            printf("chg: [0x%02lX] = 0x%02X\r\n", (unsigned long)reg, (unsigned)v);
        } else {
            printf("chg: read 0x%02lX failed\r\n", (unsigned long)reg);
        }
        return;
    }

    if (strcmp(a1, "set") == 0) {
        long reg = strtol(a2 ? a2 : "0", NULL, 0);
        long val = strtol(a3 ? a3 : "0", NULL, 0);

        if (reg >= 0 && reg <= 0xFF && val >= 0 && val <= 0xFF &&
            charger_write_reg((uint8_t)reg, (uint8_t)val)) {
            printf("chg: [0x%02lX] <- 0x%02lX\r\n", (unsigned long)reg, (unsigned long)val);
        } else {
            printf("chg: write 0x%02lX failed\r\n", (unsigned long)reg);
        }
        return;
    }

    printf("chg: unknown subcommand %s\r\n", a1);
}

static void cmd_dp(char *a1, char *a2, char *a3)
{
    if (a1 == NULL) {
        rd91_dp_dump();
        return;
    }
    if (strcmp(a1, "set") == 0 && a2 != NULL && a3 != NULL) {
        int32_t v = (int32_t)atoi(a3);
        if (rd91_dp_debug_set(a2, v)) {
            printf("dp: %s=%ld\r\n", a2, (long)v);
        } else {
            printf("dp: unknown/RO %s\r\n", a2);
        }
    } else {
        printf("dp / dp set <name> <value>\r\n");
    }
}

static void cmd_ble(char *a1, char *a2, char *a3)
{
    int phone;
    int fob;
    int smoke;

    if (a1 != NULL && strcmp(a1, "max") == 0) {
        int m = arg_int(a2, 0);
        int s = arg_int(a3, 0);

        if (!ble_app_set_role_max((uint8_t)m, (uint8_t)s)) {
            printf("ble: max requires master>=1, slave>=1, master+slave<=6\r\n");
        }
        return;
    }

    phone = ble_app_slave_num();
    fob = ble_app_fob_count();
    smoke = ble_app_smoke_count();
    printf("ble: adv=%d phone=%d fob=%d smoke=%d total=%d (slave=%d/%d master=%d/%d) mtu=%d state=%d\r\n",
           ble_app_adv_mode(), phone, fob, smoke, phone + fob + smoke,
           phone, ble_app_max_slave(), ble_app_master_num(), ble_app_max_master(),
           ble_app_mtu(), ble_app_link_state());
    printf("ble: rssi=%d dist=%um near=%u\r\n",
           (int)rd91_dp_rssi(), (unsigned)rd91_dp_distance_m(),
           (unsigned)rd91_dp_near_cnt());
}

static void cmd_apr(char *a1, char *a2, char *a3)
{
    if (a1 == NULL) {
        printf("apr: state=%s auth=%d product=debug0 fw=0.2.0 arm=%d link=0x%02X rx=%lu bad=%lu\r\n",
               apr_proto_state_str(),
               apr_proto_authed() ? 1 : 0,
               rd91_dp_arm() ? 1 : 0,
               rd91_dp_link(),
               (unsigned long)apr_proto_rx_frames(),
               (unsigned long)apr_proto_bad_frames());
        return;
    }

    if (strcmp(a1, "cmd0") == 0) {
        apr_print_cmd0();
    } else if (strcmp(a1, "cmd2") == 0) {
        apr_print_cmd2();
    } else if (strcmp(a1, "cmd3") == 0) {
        apr_print_cmd3();
    } else if (strcmp(a1, "read") == 0) {
        apr_print_read();
    } else if (strcmp(a1, "write") == 0) {
        if (a2 != NULL && strcmp(a2, "arm") == 0) {
            apr_print_write_arm(arg_int(a3, 1) != 0);
        } else if (a2 != NULL && strcmp(a2, "alarm") == 0) {
            apr_print_write_alarm((uint8_t)arg_int(a3, 1));
        } else {
            printf("apr: write arm 0|1 | alarm 1|2\r\n");
        }
    } else if (strcmp(a1, "report") == 0) {
        apr_proto_send_report();
    } else if (strcmp(a1, "evt") == 0) {
        uint8_t evt;
        if (a2 == NULL) {
            printf("apr evt panic|smoke|shock|tamper\r\n");
            return;
        }
        if (strcmp(a2, "panic") == 0) {
            evt = 1U;
        } else if (strcmp(a2, "smoke") == 0) {
            evt = 2U;
        } else if (strcmp(a2, "shock") == 0) {
            evt = 3U;
        } else if (strcmp(a2, "tamper") == 0) {
            evt = 4U;
        } else {
            printf("apr: unknown evt %s\r\n", a2);
            return;
        }
        apr_proto_send_event(evt);
        printf("apr: evt %s sent\r\n", a2);
    } else {
        printf("apr: unknown %s\r\n", a1);
    }
}

static void cmd_fob(char *a1, char *a2)
{
    int n;

    if (a1 == NULL) {
        fob_central_dump();
        return;
    }
    if (strcmp(a1, "btn") != 0) {
        printf("fob | fob btn 1..5\r\n");
        return;
    }
    n = arg_int(a2, 0);
    if (n < 1 || n > 5) {
        printf("fob btn 1..5\r\n");
        return;
    }
    hub_business_fob_btn((uint8_t)n);
}

static void cmd_auth(char *a1)
{
    if (a1 == NULL) {
        printf("auth: mode=%d\r\n", rd91_dp_auth() ? 1 : 0);
        return;
    }
    hub_business_auth(arg_int(a1, 0) != 0);
    apr_proto_send_report();
}

static void cmd_fog(char *a1)
{
    if (a1 == NULL) {
        printf("fog: cmd=%d\r\n", rd91_dp_fog_cmd() ? 1 : 0);
        return;
    }
    hub_business_fog(arg_int(a1, 0) != 0);
    apr_proto_send_report();
}

static void cmd_log(char *a1)
{
    if (a1 == NULL) {
        printf("log: async logs %s\r\n", logctl_enabled() ? "on" : "off");
        return;
    }

    if (strcmp(a1, "on") == 0) {
        logctl_set(true);
    } else if (strcmp(a1, "off") == 0) {
        logctl_set(false);
    } else {
        printf("log: unknown %s\r\n", a1);
    }
}

void console_poll(void)
{
    /* 轮询取字节（USART1 由 log_init 配好，这里不重复初始化） */
    while (USART_GetFlagStatus(CONSOLE_USART, USART_FLAG_RXDNE) != RESET) {
        char c = (char)USART_ReceiveData(CONSOLE_USART);

        if (c == '\r' || c == '\n') {
            char *argv[4] = {0};
            int argc = 0;
            char *p = s_line;

            s_line[s_len] = '\0';
            printf("\r\n");

            /* 按空格切分，最多 4 段 */
            while (*p != '\0' && argc < 4) {
                while (*p == ' ') {
                    p++;
                }
                if (*p == '\0') {
                    break;
                }
                argv[argc++] = p;
                while (*p != '\0' && *p != ' ') {
                    p++;
                }
                if (*p != '\0') {
                    *p++ = '\0';
                }
            }

            if (argc > 0) {
                const char *cmd = argv[0];

                if (strcmp(cmd, "help") == 0) {
                    console_help();
                } else if (strcmp(cmd, "ver") == 0) {
                    printf("rd91_hub033 v0.1 (%s %s), tick=%lu ms\r\n",
                           __DATE__, __TIME__, (unsigned long)tick_ms());
                } else if (strcmp(cmd, "led") == 0) {
                    cmd_led(argv[1], argv[2]);
                } else if (strcmp(cmd, "leds") == 0) {
                    printf("led1=%d led2=%d\r\n",
                           board_led1_state() ? 1 : 0,
                           board_led2_state() ? 1 : 0);
                } else if (strcmp(cmd, "key") == 0) {
                    printf("KEY1(PB1)=%d KEY2(PB2)=%d KEY4(PB3)=%d (0=pressed)\r\n",
                           GPIO_ReadInputDataBit(BOARD_KEY1_PORT, BOARD_KEY1_PIN) ? 1 : 0,
                           GPIO_ReadInputDataBit(BOARD_KEY2_PORT, BOARD_KEY2_PIN) ? 1 : 0,
                           GPIO_ReadInputDataBit(BOARD_WAKE_PORT, BOARD_WAKE_PIN) ? 1 : 0);
                } else if (strcmp(cmd, "radar") == 0) {
                    cmd_radar(argv[1]);
                } else if (strcmp(cmd, "voice") == 0) {
                    cmd_voice(argv[1], argv[2]);
                } else if (strcmp(cmd, "lcd") == 0) {
                    cmd_lcd(argv[1], argv[2], argv[3]);
                } else if (strcmp(cmd, "blk") == 0) {
                    board_lcd_backlight(strcmp(argv[1] ? argv[1] : "on", "on") == 0);
                    printf("blk: %s\r\n", argv[1] ? argv[1] : "on");
                } else if (strcmp(cmd, "imu") == 0) {
                    uint8_t addr = 0U;
                    if (!imu_probe(&addr)) {
                        printf("imu: not found (module absent or PA0/PA1 not wired)\r\n");
                    } else if (argv[1] != NULL && strcmp(argv[1], "cap") == 0) {
                        uint16_t sec = (argv[2] != NULL) ? (uint16_t)atoi(argv[2]) : 5U;
                        if (imu_capture_start(sec)) {
                            printf("imu: capture started (%us), keep console free\r\n",
                                   (unsigned)sec);
                        } else {
                            printf("imu: capture start failed\r\n");
                        }
                    } else if (argv[1] != NULL && strcmp(argv[1], "sim") == 0) {
                        imu_app_simulate_impact();
                        printf("imu: impact event simulated\r\n");
                    } else if (argv[1] != NULL && strcmp(argv[1], "algo") == 0) {
                        imu_app_status();
                    } else if (argv[1] != NULL && strcmp(argv[1], "raw") == 0) {
                        uint16_t sec = (argv[2] != NULL) ? (uint16_t)atoi(argv[2]) : 10U;
                        if (imu_capture_start_raw(sec)) {
                            printf("imu: raw started (%us), CSV: t_ms,ax,ay,az,|a|\r\n",
                                   (unsigned)sec);
                        } else {
                            printf("imu: raw start failed\r\n");
                        }
                    } else if (argv[1] != NULL && strcmp(argv[1], "dump") == 0) {
                        imu_dump_regs();
                    } else if (argv[1] != NULL && strcmp(argv[1], "int") == 0) {
                        printf("imu: motion(PB13) level=%d count=%lu, "
                               "drdy(PB12) level=%d count=%lu, anym=%d\r\n",
                               imu_motion_level() ? 1 : 0,
                               (unsigned long)imu_motion_count(),
                               imu_drdy_level() ? 1 : 0,
                               (unsigned long)imu_drdy_count(),
                               imu_any_motion_status() ? 1 : 0);
                    } else if (argv[1] != NULL && strcmp(argv[1], "read") == 0) {
                        imu_sample_t s;
                        if (imu_read(&s)) {
                            printf("imu: ax=%d ay=%d az=%d mg=%ld/%ld/%ld gx=%d gy=%d gz=%d\r\n",
                                   (int)s.ax, (int)s.ay, (int)s.az,
                                   (long)imu_raw_to_mg(s.ax),
                                   (long)imu_raw_to_mg(s.ay),
                                   (long)imu_raw_to_mg(s.az),
                                   (int)s.gx, (int)s.gy, (int)s.gz);
                        } else {
                            printf("imu: read failed\r\n");
                        }
                    } else {
                        printf("imu: found at 0x%02X, WHO_AM_I=0x05, cfg=%s\r\n",
                               addr, imu_configured() ? "ok" : "fail");
                    }
                } else if (strcmp(cmd, "alarm") == 0 || strcmp(cmd, "arm") == 0) {
                    cmd_alarm(argv[1], argv[2]);
                } else if (strcmp(cmd, "chg") == 0) {
                    cmd_charger(argv[1], argv[2], argv[3]);
                } else if (strcmp(cmd, "apr") == 0) {
                    cmd_apr(argv[1], argv[2], argv[3]);
                } else if (strcmp(cmd, "ble") == 0) {
                    cmd_ble(argv[1], argv[2], argv[3]);
                } else if (strcmp(cmd, "dp") == 0) {
                    cmd_dp(argv[1], argv[2], argv[3]);
                } else if (strcmp(cmd, "fob") == 0) {
                    cmd_fob(argv[1], argv[2]);
                } else if (strcmp(cmd, "auth") == 0) {
                    cmd_auth(argv[1]);
                } else if (strcmp(cmd, "fog") == 0) {
                    cmd_fog(argv[1]);
                } else if (strcmp(cmd, "impact") == 0) {
                    hub_business_impact(true);
                    apr_proto_send_report();
                    printf("biz: impact simulated\r\n");
                } else if (strcmp(cmd, "pair") == 0) {
                    hub_business_pair();
                } else if (strcmp(cmd, "log") == 0) {
                    cmd_log(argv[1]);
                } else {
                    printf("unknown command: %s (type help)\r\n", cmd);
                }
            }

            s_len = 0U;
            s_line[0] = '\0';
            printf("> ");

        } else if (c == 0x08 || c == 0x7F) {   /* 退格 */
            if (s_len > 0U) {
                s_len--;
                printf("\b \b");
            }
        } else if (s_len < (LINE_MAX - 1U)) {
            s_line[s_len++] = c;
            putchar(c);
        }
    }
}
