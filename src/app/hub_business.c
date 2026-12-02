/**
 * @file    hub_business.c
 * @brief   Hub 业务：Fob 按键 / 授权 / 报警 / 放烟
 */
#include <stdio.h>
#include "hub_business.h"
#include "rd91_dp.h"
#include "apr_proto.h"
#include "fob_central.h"
#include "ble_app.h"
#include "logctl.h"
#include "tick.h"

#define FOG_ACK_TIMEOUT_MS 5000U

static bool s_fog_waiting;
static uint32_t s_fog_wait_ms;

#ifdef RD91_BOARD_STB
#include "alarm.h"
#else
#include "hub_link.h"
#include "board_hub.h"
#endif

static bool s_phone;
static bool s_fob;
static bool s_smoke;

static void to_g452(const char *s)
{
#ifdef RD91_BOARD_HUB
    hub_link_send_str(s);
#else
    (void)s;
#endif
}

static void indicate(bool alarm)
{
#ifdef RD91_BOARD_HUB
    board_hub_alarm_red(alarm);
    board_hub_alarm_blue(alarm);
#else
    (void)alarm;
#endif
}

void hub_business_init(void)
{
    s_phone = false;
    s_fob = false;
    s_smoke = false;
    rd91_dp_set_link(0U);
    rd91_dp_set_auth(false);
#ifdef RD91_BOARD_STB
    alarm_set_panic(false);
    alarm_set_auth(false);
    alarm_set_mute(false);
    alarm_on_impact(false);
    alarm_set_armed(rd91_dp_arm());
#else
    indicate(false);
#endif
    if (logctl_enabled()) {
        printf("[biz] init, arm=%d\r\n", rd91_dp_arm() ? 1 : 0);
    }
}

/* 布防/撤防：DP + 执行器 + Fob/Smoke 下发（central 接上后补） */
static void apply_arm(bool on)
{
    rd91_dp_set_arm(on);
    rd91_dp_set_mute(false);
    fob_central_send_arm(on);       /* Fob/Smoke 的 arm_cmd=0x20 */
#ifdef RD91_BOARD_STB
    alarm_set_armed(on);
    if (!on) {
        alarm_set_panic(false);
    }
#else
    to_g452(on ? "ARM 1\n" : "ARM 0\n");
    if (!on) {
        indicate(false);
    }
#endif
    if (!on) {
        rd91_dp_set_alarm_state(0U);
        /* 撤防只清本地状态，不向 Smoke 写 fog_cmd=0：
         * 对端只要看到 0x21 就放烟的实现会被误触发 */
        rd91_dp_set_fog_cmd(false);
        rd91_dp_set_fog_state(0U);
    }
    if (logctl_enabled()) {
        printf("[biz] %s\r\n", on ? "arm" : "disarm");
    }
}

void hub_business_link(bool phone, bool fob, bool smoke)
{
    uint8_t bm = 0U;
    bool auth;

    s_phone = phone;
    s_fob = fob;
    s_smoke = smoke;
    if (phone) {
        bm |= 0x01U;
    }
    if (fob) {
        bm |= 0x02U;
    }
    if (smoke) {
        bm |= 0x04U;
    }
    rd91_dp_set_link(bm);

    auth = phone || fob;
    if (rd91_dp_set_auth(auth)) {
#ifdef RD91_BOARD_STB
        alarm_set_auth(auth);
#endif
        if (logctl_enabled()) {
            printf("[biz] auth_mode=%d (link=0x%02X)\r\n", auth ? 1 : 0,
                   (unsigned)bm);
        }
        apr_proto_send_report();
    }
}

void hub_business_auth(bool on)
{
    if (rd91_dp_set_auth(on)) {
#ifdef RD91_BOARD_STB
        alarm_set_auth(on);
#endif
        printf("[biz] auth_mode=%d\r\n", on ? 1 : 0);
    }
}

void hub_business_fog(bool on)
{
    rd91_dp_set_fog_cmd(on);
    rd91_dp_set_fog_state(on ? 1U : 0U);

    if (on) {
        rd91_dp_set_fog_fault(false);
        if (fob_central_ready(FOB_KIND_SMOKE)) {
            s_fog_waiting = true;
            s_fog_wait_ms = tick_ms();
        } else {
            s_fog_waiting = false;
            rd91_dp_set_fog_fault(true);
            printf("[biz] smoke not connected, fog_fault=1\r\n");
        }
    } else {
        s_fog_waiting = false;
        rd91_dp_set_fog_fault(false);
    }

    if (logctl_enabled()) {
        printf("[biz] fog_cmd %s\r\n", on ? "1" : "0");
    }
    fob_central_send_fog(on);       /* Smoke 的 fog_cmd=0x21 */
#ifdef RD91_BOARD_HUB
    to_g452(on ? "FOG 1\n" : "FOG 0\n");
#endif
}

void hub_business_poll(void)
{
    if (s_fog_waiting &&
        (uint32_t)(tick_ms() - s_fog_wait_ms) >= FOG_ACK_TIMEOUT_MS) {
        static const uint8_t dps[] = { 0x06U, 0x2AU };
        s_fog_waiting = false;
        rd91_dp_set_fog_fault(true);
        printf("[biz] smoke no fog ack in 5s\r\n");
        apr_proto_send_dps(dps, sizeof(dps));
    }
}

void hub_business_smoke_fog_state(uint8_t state)
{
    (void)state;
    if (s_fog_waiting || rd91_dp_fog_fault()) {
        s_fog_waiting = false;
        rd91_dp_set_fog_fault(false);
    }
}

void hub_business_event(uint8_t event_type)
{
    uint8_t alarm;

    switch (event_type) {
    case 1U: alarm = 2U; break;   /* panic  -> intrusion */
    case 2U: alarm = 2U; break;   /* smoke  -> intrusion */
    case 3U: alarm = 1U; break;   /* shock */
    case 4U: alarm = 3U; break;   /* tamper */
    default: return;
    }

    printf("[biz] manual event %u\r\n", (unsigned)event_type);
    rd91_dp_set_alarm_state(alarm);

#ifdef RD91_BOARD_STB
    alarm_set_mute(false);
    alarm_set_panic(true);        /* 手动报警 bypass auth */
#else
    to_g452("ALARM\n");
    indicate(true);
#endif

    /* 手动报警/砸车/烟感都放烟；防拆不放 */
    if (event_type <= 3U) {
        hub_business_fog(true);
    }
}

void hub_business_impact(bool on)
{
    rd91_dp_set_mute(false);
#ifdef RD91_BOARD_STB
    alarm_on_impact(on);
#else
    to_g452(on ? "IMPACT 1\n" : "IMPACT 0\n");
#endif

    if (on) {
        if (rd91_dp_auth()) {
            printf("[biz] impact ignored (auth_mode=1)\r\n");
        } else {
            rd91_dp_set_alarm_state(1U);
            hub_business_fog(true);
            indicate(true);
        }
    } else {
        rd91_dp_set_alarm_state(0U);
    }
}

void hub_business_fob_btn(uint8_t code)
{
    bool on;

    if (code < 1U || code > 5U) {
        return;
    }
    rd91_dp_set_fob_btn(code);
    printf("[fob] btn %u\r\n", (unsigned)code);

    switch (code) {
    case 1U:
        apply_arm(true);
        break;
    case 2U:
        apply_arm(false);
        break;
    case 3U:                       /* 手动报警：主机语音 -> 放烟 */
        hub_business_event(1U);
        break;
    case 4U:                       /* 静音，不撤防 */
        rd91_dp_set_mute(true);
        rd91_dp_set_alarm_state(0U);
#ifdef RD91_BOARD_STB
        alarm_set_panic(false);
        alarm_set_mute(true);
#else
        to_g452("MUTE\n");
        indicate(false);
#endif
        break;
    case 5U:
        hub_business_pair();
        break;
    default:
        break;
    }

    apr_proto_send_report();
}

void hub_business_dp_write(const dp_item_t *items, size_t cnt)
{
    size_t i;

    if (items == NULL) {
        return;
    }

    for (i = 0U; i < cnt; i++) {
        switch (items[i].dpid) {
        case 0x20U:                /* arm_cmd */
            apply_arm(items[i].v.u8 != 0U);
            break;
        case 0x21U:                /* alarm_mute */
#ifdef RD91_BOARD_STB
            alarm_set_mute(items[i].v.u8 != 0U);
#endif
            if (items[i].v.u8 != 0U) {
                rd91_dp_set_alarm_state(0U);
            }
            break;
        case 0x26U:                /* fog_cmd */
            hub_business_fog(items[i].v.u8 != 0U);
            break;
        case 0x29U:                /* alarm_cmd: 1=手动报警, 2=取消/静音 */
            if (items[i].v.u8 == 1U) {
                hub_business_event(1U);
            } else if (items[i].v.u8 == 2U) {
                rd91_dp_set_mute(true);
                rd91_dp_set_alarm_state(0U);
#ifdef RD91_BOARD_STB
                alarm_set_panic(false);
                alarm_set_mute(true);
#else
                to_g452("MUTE\n");
                indicate(false);
#endif
            }
            break;
        default:
            break;
        }
    }
}

void hub_business_pair(void)
{
    printf("[biz] pairing window: drop Fob link, rescan in 5s\r\n");
    /* 配对语义：先断开已绑定的 Fob，等待双方重新进入配对 */
    ble_app_disconnect_fob();
    to_g452("PAIR\n");
}
