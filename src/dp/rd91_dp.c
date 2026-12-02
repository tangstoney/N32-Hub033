/**
 * @file    rd91_dp.c
 * @brief   rd91 Hub DP 点表与状态（草拟）
 */
#include <stdio.h>
#include <string.h>
#include "rd91_dp.h"
#include "tick.h"

/* 点位描述表：dpid | type | rw | vlen | name | role | read_all */
const dp_desc_t rd91_dp_table[] =
{
    { 0x01, DP_TYPE_U8,       0, 1, "batt",              NULL,           1 },
    { 0x02, DP_TYPE_VERSION3, 0, 3, "fw_version",        NULL,           1 },
    { 0x03, DP_TYPE_ENUM,     0, 1, "arm_state",         NULL,           1 },
    { 0x04, DP_TYPE_ENUM,     0, 1, "vehicle_state",     NULL,           1 },
    { 0x05, DP_TYPE_ENUM,     0, 1, "alarm_state",       NULL,           1 },
    { 0x06, DP_TYPE_ENUM,     0, 1, "fog_state",         NULL,           1 },
    { 0x07, DP_TYPE_ENUM,     0, 1, "charge_state",      NULL,           1 },
    { 0x08, DP_TYPE_U8,       0, 1, "link_bitmap",       NULL,           1 },
    { 0x09, DP_TYPE_U8,       0, 1, "alert_bitmap",      "alert_state",  1 },
    { 0x0A, DP_TYPE_I8,       0, 1, "rssi",              NULL,           1 },
    { 0x0B, DP_TYPE_U32,      0, 4, "uptime_s",          NULL,           1 },
    { 0x0C, DP_TYPE_ENUM,     0, 1, "fob_batt",          NULL,           1 },
    { 0x0D, DP_TYPE_ENUM,     0, 1, "smoke_batt",        NULL,           1 },
    { 0x0E, DP_TYPE_U8,       0, 1, "fob_alert",         NULL,           1 },
    { 0x0F, DP_TYPE_U8,       0, 1, "smoke_alert",       NULL,           1 },
    { 0x10, DP_TYPE_U8,       0, 1, "distance_m",        NULL,           1 },
    { 0x11, DP_TYPE_U8,       0, 1, "near_unauth_cnt",   NULL,           1 },
    { 0x12, DP_TYPE_BOOL,     0, 1, "auth_mode",         NULL,           1 },
    { 0x13, DP_TYPE_U8,       0, 1, "fob_btn",           NULL,           1 },

    { 0x20, DP_TYPE_ENUM,     1, 1, "arm_cmd",           NULL,           0 },
    { 0x21, DP_TYPE_BOOL,     1, 1, "alarm_mute",        NULL,           1 },
    { 0x22, DP_TYPE_U8,       1, 1, "shock_sensitivity", NULL,           1 },
    { 0x23, DP_TYPE_BOOL,     1, 1, "voice_enable",      NULL,           1 },
    { 0x24, DP_TYPE_BOOL,     1, 1, "radar_enable",      NULL,           1 },
    { 0x25, DP_TYPE_U32,      1, 4, "report_interval_s", "report_period",1 },
    { 0x26, DP_TYPE_BOOL,     1, 1, "fog_cmd",           NULL,           0 },
    { 0x27, DP_TYPE_VERSION3, 0, 3, "fob_fw",            NULL,           1 },
    { 0x28, DP_TYPE_VERSION3, 0, 3, "smoke_fw",          NULL,           1 },
    { 0x29, DP_TYPE_ENUM,     1, 1, "alarm_cmd",         NULL,           0 },
    { 0x2A, DP_TYPE_BOOL,     0, 1, "fog_fault",         NULL,           1 },
};

const size_t rd91_dp_table_n = sizeof(rd91_dp_table) / sizeof(rd91_dp_table[0]);

static bool     s_armed;
static uint8_t  s_batt;
static uint8_t  s_vehicle_state;
static uint8_t  s_alarm_state;
static uint8_t  s_fog_state;
static uint8_t  s_charge_state;
static uint8_t  s_link_bitmap;
static uint8_t  s_alert_bitmap;
static int8_t   s_rssi;
static uint8_t  s_near_cnt;
static uint8_t  s_fob_batt;
static uint8_t  s_smoke_batt;
static uint8_t  s_fob_alert;
static uint8_t  s_smoke_alert;
static bool     s_auth_mode;
static uint8_t  s_fob_btn;
static bool     s_fog_cmd;
static uint8_t  s_fob_fw[3] = { 0x00U, 0x01U, 0x00U };
static uint8_t  s_smoke_fw[3] = { 0x00U, 0x01U, 0x00U };
static uint8_t  s_alarm_cmd;
static bool     s_fog_fault;
static uint8_t  s_alarm_mute;
static uint8_t  s_shock_sensitivity;
static uint8_t  s_voice_enable;
static uint8_t  s_radar_enable;
static uint32_t s_report_interval_s;

/* 理想自由空间：RSSI0 = -59 dBm @1m, n = 2
 * d = 10^((-59 - rssi)/20)，表覆盖 -59..-99 dBm，单位米，夹到 1..100 */
static const uint8_t k_dist_m[41] =
{
    1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4,
    4, 4, 5, 6, 6, 7, 8, 9, 10, 11, 13, 14,
    16, 18, 20, 22, 25, 28, 32, 35, 40, 45, 50, 56,
    63, 71, 79, 89, 100,
};

static uint8_t rssi_to_distance_m(int8_t rssi)
{
    if (rssi == 0) {
        return 0U;          /* 还没有 RSSI */
    }
    if (rssi >= -59) {
        return 1U;
    }
    if (rssi <= -99) {
        return 100U;
    }
    return k_dist_m[(int)(-59 - rssi)];
}

void rd91_dp_init(void)
{
    s_armed = false;
    s_batt = 0xFFU;
    s_vehicle_state = 0U;
    s_alarm_state = 0U;
    s_fog_state = 0U;
    s_charge_state = 0U;
    s_link_bitmap = 0U;   /* 实际连接由 ble_app 更新 */
    s_alert_bitmap = 0U;
    s_rssi = 0;
    s_near_cnt = 0U;
    s_fob_batt = 0U;
    s_smoke_batt = 0U;
    s_fob_alert = 0U;
    s_smoke_alert = 0U;
    s_auth_mode = false;
    s_fob_btn = 0U;
    s_fog_cmd = false;
    s_alarm_cmd = 0U;
    s_fog_fault = false;
    s_alarm_mute = 0U;
    s_shock_sensitivity = 1U;
    s_voice_enable = 1U;
    s_radar_enable = 1U;
    s_report_interval_s = 7200U;
}

static const dp_desc_t *find_desc(uint8_t dpid)
{
    return dp_desc_find(rd91_dp_table, rd91_dp_table_n, dpid);
}

bool rd91_dp_get_one(uint8_t dpid, dp_item_t *item)
{
    if (item == NULL) {
        return false;
    }

    switch (dpid) {
    case 0x01:   /* batt: G452 未到前可 dp set batt 模拟 */
        dp_item_u8(item, dpid, s_batt);
        return true;
    case 0x02:   /* fw 0.2.0 */
        dp_item_version3(item, dpid, 0x00U, 0x02U, 0x00U);
        return true;
    case 0x03:
        dp_item_enum(item, dpid, s_armed ? 1U : 0U);
        return true;
    case 0x04:
        dp_item_enum(item, dpid, s_vehicle_state);
        return true;
    case 0x05:
        dp_item_enum(item, dpid, s_alarm_state);
        return true;
    case 0x06:
        dp_item_enum(item, dpid, s_fog_state);
        return true;
    case 0x07:
        dp_item_enum(item, dpid, s_charge_state);
        return true;
    case 0x08:
        dp_item_u8(item, dpid, s_link_bitmap);
        return true;
    case 0x09:
        dp_item_u8(item, dpid, s_alert_bitmap);
        return true;
    case 0x0A:
        dp_item_i8(item, dpid, s_rssi);
        return true;
    case 0x0B:
        dp_item_u32(item, dpid, tick_ms() / 1000U);
        return true;
    case 0x0C:
        dp_item_enum(item, dpid, s_fob_batt);
        return true;
    case 0x0D:
        dp_item_enum(item, dpid, s_smoke_batt);
        return true;
    case 0x0E:
        dp_item_u8(item, dpid, s_fob_alert);
        return true;
    case 0x0F:
        dp_item_u8(item, dpid, s_smoke_alert);
        return true;
    case 0x10:
        dp_item_u8(item, dpid, rssi_to_distance_m(s_rssi));
        return true;
    case 0x11:
        dp_item_u8(item, dpid, s_near_cnt);
        return true;
    case 0x12:
        dp_item_bool(item, dpid, s_auth_mode ? 1U : 0U);
        return true;
    case 0x13:
        dp_item_u8(item, dpid, s_fob_btn);
        return true;
    case 0x26:
        dp_item_bool(item, dpid, s_fog_cmd ? 1U : 0U);
        return true;
    case 0x27:
        dp_item_version3(item, dpid, s_fob_fw[0], s_fob_fw[1], s_fob_fw[2]);
        return true;
    case 0x28:
        dp_item_version3(item, dpid, s_smoke_fw[0], s_smoke_fw[1], s_smoke_fw[2]);
        return true;
    case 0x29:
        dp_item_enum(item, dpid, s_alarm_cmd);
        return true;
    case 0x2A:
        dp_item_bool(item, dpid, s_fog_fault ? 1U : 0U);
        return true;
    case 0x20:
        dp_item_enum(item, dpid, s_armed ? 1U : 0U);
        return true;
    case 0x21:
        dp_item_bool(item, dpid, s_alarm_mute);
        return true;
    case 0x22:
        dp_item_u8(item, dpid, s_shock_sensitivity);
        return true;
    case 0x23:
        dp_item_bool(item, dpid, s_voice_enable);
        return true;
    case 0x24:
        dp_item_bool(item, dpid, s_radar_enable);
        return true;
    case 0x25:
        dp_item_u32(item, dpid, s_report_interval_s);
        return true;
    default:
        return false;
    }
}

size_t rd91_dp_get_all(dp_item_t *items, size_t cap)
{
    size_t i;
    size_t n = 0U;

    if (items == NULL) {
        return 0U;
    }
    for (i = 0U; i < rd91_dp_table_n && n < cap; i++) {
        if (rd91_dp_table[i].read_all &&
            rd91_dp_get_one(rd91_dp_table[i].dpid, &items[n])) {
            n++;
        }
    }
    return n;
}

size_t rd91_dp_get_named(const uint8_t *dpids, size_t cnt,
                         dp_item_t *items, size_t cap)
{
    size_t i;
    size_t n = 0U;

    if (dpids == NULL || items == NULL) {
        return 0U;
    }
    for (i = 0U; i < cnt && n < cap; i++) {
        if (find_desc(dpids[i]) != NULL &&
            rd91_dp_get_one(dpids[i], &items[n])) {
            n++;
        }
    }
    return n;
}

bool rd91_dp_apply(const dp_item_t *items, size_t cnt)
{
    size_t i;

    if (items == NULL) {
        return false;
    }

    for (i = 0U; i < cnt; i++) {
        const dp_desc_t *d = find_desc(items[i].dpid);
        if (d == NULL || d->rw == 0U) {
            return false;
        }
        switch (items[i].dpid) {
        case 0x20:
            if (items[i].v.u8 > 1U) {
                return false;
            }
            s_armed = (items[i].v.u8 != 0U);
            break;
        case 0x21:
            s_alarm_mute = items[i].v.u8 ? 1U : 0U;
            break;
        case 0x22:
            s_shock_sensitivity = items[i].v.u8;
            break;
        case 0x23:
            s_voice_enable = items[i].v.u8 ? 1U : 0U;
            break;
        case 0x24:
            s_radar_enable = items[i].v.u8 ? 1U : 0U;
            break;
        case 0x25:
            s_report_interval_s = items[i].v.u32;
            break;
        case 0x26:
            s_fog_cmd = (items[i].v.u8 != 0U);
            break;
        case 0x29:
            if (items[i].v.u8 > 2U) {
                return false;
            }
            s_alarm_cmd = items[i].v.u8;
            break;
        default:
            return false;
        }
    }
    return true;
}

bool rd91_dp_arm(void)
{
    return s_armed;
}

bool rd91_dp_set_arm(bool on)
{
    s_armed = on;
    return true;
}

void rd91_dp_set_alarm(uint8_t alarm_state, uint8_t alert_bitmap)
{
    s_alarm_state = alarm_state;
    s_alert_bitmap = alert_bitmap;
}

void rd91_dp_set_alarm_state(uint8_t alarm_state)
{
    s_alarm_state = alarm_state;
}

void rd91_dp_set_mute(bool on)
{
    s_alarm_mute = on ? 1U : 0U;
}

void rd91_dp_set_link(uint8_t bitmap)
{
    s_link_bitmap = bitmap;
}

void rd91_dp_set_rssi(int8_t rssi)
{
    s_rssi = rssi;
}

uint8_t rd91_dp_link(void)
{
    return s_link_bitmap;
}

int8_t rd91_dp_rssi(void)
{
    return s_rssi;
}

uint8_t rd91_dp_distance_m(void)
{
    return rssi_to_distance_m(s_rssi);
}

uint8_t rd91_dp_near_cnt(void)
{
    return s_near_cnt;
}

bool rd91_dp_set_near_cnt(uint8_t count)
{
    bool changed = (s_near_cnt != count);

    s_near_cnt = count;
    if (count > 0U) {
        s_alert_bitmap |= 0x20U;      /* bit5：附近有未授权设备 */
    } else {
        s_alert_bitmap &= (uint8_t)~0x20U;
    }
    return changed;
}

bool rd91_dp_set_auth(bool on)
{
    bool changed = (s_auth_mode != on);

    s_auth_mode = on;
    return changed;
}

bool rd91_dp_auth(void)
{
    return s_auth_mode;
}

bool rd91_dp_set_fob_btn(uint8_t code)
{
    bool changed = (s_fob_btn != code);

    s_fob_btn = code;
    return changed;
}

uint8_t rd91_dp_fob_btn(void)
{
    return s_fob_btn;
}

bool rd91_dp_set_fog_cmd(bool on)
{
    bool changed = (s_fog_cmd != on);

    s_fog_cmd = on;
    return changed;
}

bool rd91_dp_fog_cmd(void)
{
    return s_fog_cmd;
}

void rd91_dp_set_fog_state(uint8_t state)
{
    s_fog_state = state;
}

void rd91_dp_set_fog_fault(bool on)
{
    s_fog_fault = on;
}

bool rd91_dp_fog_fault(void)
{
    return s_fog_fault;
}

void rd91_dp_set_fob_batt(uint8_t level)
{
    s_fob_batt = level;
}

void rd91_dp_set_smoke_batt(uint8_t level)
{
    s_smoke_batt = level;
}

void rd91_dp_set_fob_alert(uint8_t bits)
{
    s_fob_alert = bits;
}

void rd91_dp_set_smoke_alert(uint8_t bits)
{
    s_smoke_alert = bits;
}

void rd91_dp_set_fob_fw(const uint8_t *ver)
{
    if (ver != NULL) {
        memcpy(s_fob_fw, ver, sizeof(s_fob_fw));
    }
}

void rd91_dp_set_smoke_fw(const uint8_t *ver)
{
    if (ver != NULL) {
        memcpy(s_smoke_fw, ver, sizeof(s_smoke_fw));
    }
}

bool rd91_dp_debug_set(const char *name, int32_t value)
{
    const dp_desc_t *d;

    if (name == NULL) {
        return false;
    }
    if (strcmp(name, "arm") == 0) {
        s_armed = (value != 0);
        return true;
    }

    /* 台架短名别名 */
    if (strcmp(name, "vehicle") == 0) {
        name = "vehicle_state";
    } else if (strcmp(name, "alarm") == 0) {
        name = "alarm_state";
    } else if (strcmp(name, "fog") == 0) {
        name = "fog_state";
    } else if (strcmp(name, "charge") == 0) {
        name = "charge_state";
    } else if (strcmp(name, "alert") == 0) {
        name = "alert_bitmap";
    } else if (strcmp(name, "link") == 0) {
        name = "link_bitmap";
    } else if (strcmp(name, "mute") == 0) {
        name = "alarm_mute";
    } else if (strcmp(name, "shock") == 0) {
        name = "shock_sensitivity";
    } else if (strcmp(name, "voice") == 0) {
        name = "voice_enable";
    } else if (strcmp(name, "radar") == 0) {
        name = "radar_enable";
    } else if (strcmp(name, "report") == 0) {
        name = "report_interval_s";
    } else if (strcmp(name, "near") == 0) {
        return rd91_dp_set_near_cnt((uint8_t)value);
    } else if (strcmp(name, "auth") == 0) {
        name = "auth_mode";
    } else if (strcmp(name, "btn") == 0) {
        name = "fob_btn";
    } else if (strcmp(name, "fogcmd") == 0) {
        name = "fog_cmd";
    }

    d = dp_desc_find_by_name(rd91_dp_table, rd91_dp_table_n, name);
    if (d == NULL) {
        return false;
    }

    switch (d->dpid) {
    case 0x01: s_batt = (uint8_t)value; return true;
    case 0x03: s_armed = (value != 0); return true;
    case 0x04: s_vehicle_state = (uint8_t)value; return true;
    case 0x05: s_alarm_state = (uint8_t)value; return true;
    case 0x06: s_fog_state = (uint8_t)value; return true;
    case 0x07: s_charge_state = (uint8_t)value; return true;
    case 0x08: s_link_bitmap = (uint8_t)value; return true;
    case 0x09: s_alert_bitmap = (uint8_t)value; return true;
    case 0x0A: s_rssi = (int8_t)value; return true;
    case 0x0C: s_fob_batt = (uint8_t)value; return true;
    case 0x0D: s_smoke_batt = (uint8_t)value; return true;
    case 0x0E: s_fob_alert = (uint8_t)value; return true;
    case 0x0F: s_smoke_alert = (uint8_t)value; return true;
    case 0x10: return false;
    case 0x11: return rd91_dp_set_near_cnt((uint8_t)value);
    case 0x12: s_auth_mode = (value != 0); return true;
    case 0x13: s_fob_btn = (uint8_t)value; return true;
    case 0x20: s_armed = (value != 0); return true;
    case 0x21: s_alarm_mute = (value != 0) ? 1U : 0U; return true;
    case 0x22: s_shock_sensitivity = (uint8_t)value; return true;
    case 0x23: s_voice_enable = (value != 0) ? 1U : 0U; return true;
    case 0x24: s_radar_enable = (value != 0) ? 1U : 0U; return true;
    case 0x25: s_report_interval_s = (uint32_t)value; return true;
    case 0x26: s_fog_cmd = (value != 0); return true;
    case 0x29: s_alarm_cmd = (uint8_t)value; return true;
    case 0x2A: s_fog_fault = (value != 0); return true;
    default: return false;
    }
}

void rd91_dp_dump(void)
{
    size_t i;

    for (i = 0U; i < rd91_dp_table_n; i++) {
        const dp_desc_t *d = &rd91_dp_table[i];
        dp_item_t it;

        if (!rd91_dp_get_one(d->dpid, &it)) {
            continue;
        }

        printf("dp %-16s 0x%02X = ", d->name, d->dpid);
        switch (d->type) {
        case DP_TYPE_U8:
        case DP_TYPE_BOOL:
        case DP_TYPE_ENUM:
            printf("%u", (unsigned)it.v.u8);
            break;
        case DP_TYPE_I8:
            printf("%d", (int)it.v.i8);
            break;
        case DP_TYPE_U16:
            printf("%u", (unsigned)it.v.u16);
            break;
        case DP_TYPE_I16:
            printf("%d", (int)it.v.i16);
            break;
        case DP_TYPE_U32:
            printf("%lu", (unsigned long)it.v.u32);
            break;
        case DP_TYPE_VERSION3:
            printf("%u.%u.%u", (unsigned)it.v.b[0], (unsigned)it.v.b[1], (unsigned)it.v.b[2]);
            break;
        default:
            printf("?");
            break;
        }
        printf("\r\n");
    }
}
