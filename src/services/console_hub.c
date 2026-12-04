/**
 * @file    console_hub.c
 * @brief   Hub WB033 命令行：电源/按键/报警灯/G452/片间 UART/电量计
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "console_hub.h"
#include "board_hub.h"
#include "hub_link.h"
#include "apr_proto.h"
#include "rd91_dp.h"
#include "hub_business.h"
#include "fob_central.h"
#include "ble_app.h"
#include "cw2217.h"
#include "logctl.h"
#include "tick.h"
#include "n32wb033.h"
#include "n32wb033_usart.h"

#define CONSOLE_USART   USART1
#define LINE_MAX        64U

static char s_line[LINE_MAX];
static uint8_t s_len;

static int arg_int(const char *s, int def)
{
    if (s == NULL || *s == '\0') {
        return def;
    }
    return atoi(s);
}

static bool arg_on(const char *s)
{
    return s != NULL && strcmp(s, "on") == 0;
}

static bool rail_parse(const char *name, board_pwr_rail_t *rail)
{
    uint8_t i;

    if (name == NULL || rail == NULL) {
        return false;
    }
    for (i = 0U; i < BOARD_PWR_COUNT; i++) {
        if (strcmp(name, board_hub_pwr_name((board_pwr_rail_t)i)) == 0) {
            *rail = (board_pwr_rail_t)i;
            return true;
        }
    }
    return false;
}

void console_hub_init(void)
{
    s_len = 0U;
    s_line[0] = '\0';
}

void console_hub_help(void)
{
    printf("\r\n========== RD91 Hub WB033 (IMB-WB033-CAR01) ==========\r\n");
    printf(" help                 - this list\r\n");
    printf(" ver                  - version / tick\r\n");
    printf(" pwr                  - list rails\r\n");
    printf(" pwr <rail> <on|off>  - rail: 24g pa code imu lcd led\r\n");
    printf(" pwr all <on|off>     - all rails\r\n");
    printf(" g452                 - show BOOT0/NRST state\r\n");
    printf(" g452 boot0 <0|1>     - drive G452 BOOT0\r\n");
    printf(" g452 hold <0|1>      - 1 = hold G452 in reset\r\n");
    printf(" g452 reset           - 20ms reset pulse\r\n");
    printf(" alm                  - show alarm LEDs\r\n");
    printf(" alm red|blue|both <on|off>\r\n");
    printf(" btn                  - read RESET/PAIR buttons (1=pressed)\r\n");
    printf(" link                 - send a test frame to G452\r\n");
    printf(" link read            - dump received bytes\r\n");
    printf(" link stat            - RX/overflow counters\r\n");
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


#if RD91_GAUGE_BENCH_WB033
    printf(" gauge                - CW2217 on eval I2C1 PA1/PA0 (bench)\r\n");
#else
    printf(" gauge                - CW2217 info (on G452 I2C1, not WB033)\r\n");
#endif
    printf(" log <on|off>         - async logs\r\n");
    printf("======================================================\r\n");
}

static void cmd_pwr(char *a1, char *a2)
{
    board_pwr_rail_t rail;
    uint8_t i;

    if (a1 == NULL) {
        for (i = 0U; i < BOARD_PWR_COUNT; i++) {
            printf("pwr %-4s = %s\r\n",
                   board_hub_pwr_name((board_pwr_rail_t)i),
                   board_hub_power_state((board_pwr_rail_t)i) ? "on" : "off");
        }
        return;
    }

    if (strcmp(a1, "all") == 0) {
        board_hub_power_all(arg_on(a2));
        printf("pwr: all %s\r\n", arg_on(a2) ? "on" : "off");
        return;
    }

    if (!rail_parse(a1, &rail)) {
        printf("pwr: unknown rail %s\r\n", a1);
        return;
    }

    if (a2 == NULL) {
        printf("pwr: %s = %s\r\n", board_hub_pwr_name(rail),
               board_hub_power_state(rail) ? "on" : "off");
        return;
    }

    board_hub_power(rail, arg_on(a2));
    printf("pwr: %s %s\r\n", board_hub_pwr_name(rail), arg_on(a2) ? "on" : "off");
}

static void cmd_g452(char *a1, char *a2)
{
    if (a1 == NULL) {
        bool boot0 = false;
        bool hold = false;
        board_hub_g452_state(&boot0, &hold);
        printf("g452: BOOT0=%d, NRST=%s\r\n", boot0 ? 1 : 0,
               hold ? "held in reset" : "released");
        return;
    }

    if (strcmp(a1, "boot0") == 0) {
        board_hub_g452_boot0(arg_int(a2, 0) != 0);
        printf("g452: BOOT0=%d\r\n", arg_int(a2, 0) != 0);
    } else if (strcmp(a1, "hold") == 0) {
        board_hub_g452_reset(arg_int(a2, 1) != 0);
        printf("g452: %s\r\n", arg_int(a2, 1) ? "held in reset" : "released");
    } else if (strcmp(a1, "reset") == 0) {
        board_hub_g452_reset_pulse();
        printf("g452: reset pulse done\r\n");
    } else {
        printf("g452: unknown %s\r\n", a1);
    }
}

static void cmd_alm(char *a1, char *a2)
{
    static bool red;
    static bool blue;

    if (a1 == NULL) {
        printf("alm: red=%d blue=%d\r\n", red ? 1 : 0, blue ? 1 : 0);
        return;
    }

    if (strcmp(a1, "red") == 0) {
        red = arg_on(a2);
    } else if (strcmp(a1, "blue") == 0) {
        blue = arg_on(a2);
    } else if (strcmp(a1, "both") == 0) {
        red = arg_on(a2);
        blue = arg_on(a2);
    } else {
        printf("alm: unknown %s\r\n", a1);
        return;
    }

    board_hub_alarm_led(red, blue);
    printf("alm: red=%d blue=%d\r\n", red ? 1 : 0, blue ? 1 : 0);
}

static void cmd_link(char *a1)
{
    uint8_t buf[32];
    uint16_t n;
    uint16_t i;

    if (a1 == NULL) {
        hub_link_send_str("RD91-HUB\n");
        printf("link: sent test frame\r\n");
        return;
    }

    if (strcmp(a1, "read") == 0) {
        n = hub_link_read(buf, (uint16_t)sizeof(buf));
        printf("link: %u bytes\r\n", (unsigned)n);
        for (i = 0U; i < n; i++) {
            printf("%02X ", buf[i]);
        }
        if (n > 0U) {
            printf("\r\n");
        }
        return;
    }

    if (strcmp(a1, "stat") == 0) {
        printf("link: rx=%lu overflow=%lu\r\n",
               (unsigned long)hub_link_rx_count(),
               (unsigned long)hub_link_overflow_count());
        return;
    }

    printf("link: unknown %s\r\n", a1);
}

static void cmd_gauge(void)
{
#if RD91_GAUGE_BENCH_WB033
    I2C_Module *bus = cw2217_bus_init_wb033_eval();
    cw2217_data_t d;

    if (!cw2217_init(bus)) {
        printf("gauge: no ACK on I2C1 (PA1/PA0), check wiring\r\n");
        return;
    }
    if (!cw2217_read_all(&d)) {
        printf("gauge: read failed\r\n");
        return;
    }
    printf("gauge: ver=0x%02X fw=0x%02X\r\n", d.version, d.fw_version);
    printf("gauge: %u mV, %d mA, SOC=%u.%02u%%, %d.%d C, cycles=%u\r\n",
           (unsigned)d.voltage_mv, (int)d.current_ma,
           (unsigned)d.soc_pct, (unsigned)(d.soc_centi % 100U),
           (int)(d.temp_deci_c / 10), (int)(d.temp_deci_c % 10),
           (unsigned)d.cycles);
#else
    printf("gauge: CW2217 is on G452 I2C1 (PB6/PB7), not routed to WB033\r\n");
    printf("gauge: build with RD91_GAUGE_BENCH_WB033=1 only for eval-board bench\r\n");
#endif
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

void console_hub_poll(void)
{
    while (USART_GetFlagStatus(CONSOLE_USART, USART_FLAG_RXDNE) != RESET) {
        char c = (char)USART_ReceiveData(CONSOLE_USART);

        if (c == '\r' || c == '\n') {
            char *argv[4] = {0};
            int argc = 0;
            char *p = s_line;

            s_line[s_len] = '\0';
            printf("\r\n");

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
                    console_hub_help();
                } else if (strcmp(cmd, "ver") == 0) {
                    printf("rd91_hub033 hub-fw v0.2 (%s %s), tick=%lu ms\r\n",
                           __DATE__, __TIME__, (unsigned long)tick_ms());
                } else if (strcmp(cmd, "pwr") == 0) {
                    cmd_pwr(argv[1], argv[2]);
                } else if (strcmp(cmd, "g452") == 0) {
                    cmd_g452(argv[1], argv[2]);
                } else if (strcmp(cmd, "alm") == 0) {
                    cmd_alm(argv[1], argv[2]);
                } else if (strcmp(cmd, "btn") == 0) {
                    printf("btn: RESET=%d PAIR=%d (1=pressed)\r\n",
                           board_hub_button_reset() ? 1 : 0,
                           board_hub_button_pair() ? 1 : 0);
                } else if (strcmp(cmd, "link") == 0) {
                    cmd_link(argv[1]);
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
                } else if (strcmp(cmd, "gauge") == 0) {
                    cmd_gauge();
                } else if (strcmp(cmd, "log") == 0) {
                    cmd_log(argv[1]);
                } else {
                    printf("unknown command: %s (type help)\r\n", cmd);
                }
            }

            s_len = 0U;
            s_line[0] = '\0';
            printf("> ");
        } else if (c == 0x08 || c == 0x7F) {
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
