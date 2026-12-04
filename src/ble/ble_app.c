/**
 * @file    ble_app.c
 * @brief   BLE 初始化：APR-debug0 广播 + 0xFFF0 服务
 */
#include <string.h>
#include <stdio.h>

#include "n32wb033.h"
#include "gapm_task.h"
#include "gapc_task.h"
#include "ns_ble.h"
#include "app_user_config.h"
#include "hub_app.h"
#include "ble_app.h"
#include "apr_proto.h"
#include "hub_business.h"
#include "fob_central.h"
#include "rd91_dp.h"
#include "logctl.h"
#include "tick.h"

static volatile int s_adv_mode = -1;
static volatile int s_slave_num;
static volatile int s_master_num;

/* 近距扫描：只统计 ≤2m 的广播设备，不做白名单 */
#define NEAR_MAX            8U
#define NEAR_EXPIRE_MS      5000U
#define NEAR_RSSI_2M        (-65)   /* -59 @1m, n=2 -> 2m = -65 dBm */
#define NEAR_REPORT_MIN_MS  10000U  /* 近场数量变化最多 10s 上报一次 */

/* Hub 作为 central 连 Fob/Smoke 的状态机 */
#define LINK_DELETE_WAIT_MS     200U
#define LINK_CONNECT_TIMEOUT_MS 8000U
#define LINK_RETRY_MS           5000U
#define LINK_SETTLE_MS          500U

enum
{
    LINK_IDLE = 0,
    LINK_WAIT_DELETE,
    LINK_CONNECTING,
    LINK_CONNECTED
};

typedef struct
{
    uint8_t  addr[6];
    uint8_t  type;
    uint32_t last_ms;
    int8_t   rssi;
} near_dev_t;

static near_dev_t s_near[NEAR_MAX];
static uint8_t    s_near_cnt;
static bool       s_near_pending;
static uint32_t   s_near_report_ms;
static volatile bool s_scan_on;
static uint32_t   s_scan_start_ms;
static uint32_t   s_scan_next_ms;

static uint8_t  s_link_state = LINK_IDLE;
static uint8_t  s_target_addr[6];
static uint8_t  s_target_type;
static uint8_t  s_target_kind;
static uint32_t s_link_t;
static uint32_t s_link_retry_ms;

/* 多路 master 连接：按 conidx 记账，支持多把 Fob + 1 个 Smoke */
static uint16_t s_conn_conhdl[APP_CON_IDX_MAX];
static uint8_t  s_conn_kind[APP_CON_IDX_MAX];
static bool     s_conn_active[APP_CON_IDX_MAX];
static uint8_t  s_fob_count;
static uint8_t  s_smoke_count;
static uint8_t  s_last_phone;
static uint8_t  s_last_fob;
static uint8_t  s_last_smoke;

/* 运行时可调的角色上限；默认取 app_user_config.h 的值 */
static uint8_t  s_max_master = BLE_MASTER_CONN;
static uint8_t  s_max_slave  = BLE_SLAVE_CONN;

static void log_link_counts(void)
{
    uint8_t phone = (uint8_t)s_slave_num;

    if (phone == s_last_phone && s_fob_count == s_last_fob &&
        s_smoke_count == s_last_smoke) {
        return;
    }
    s_last_phone = phone;
    s_last_fob = s_fob_count;
    s_last_smoke = s_smoke_count;
    printf("[ble] links: phone=%u fob=%u smoke=%u total=%u (slave=%d master=%d)\r\n",
           (unsigned)phone, (unsigned)s_fob_count, (unsigned)s_smoke_count,
           (unsigned)(phone + s_fob_count + s_smoke_count),
           (int)s_slave_num, (int)s_master_num);
}

static void app_user_msg_handler(ke_msg_id_t const msgid, void const *p_param)
{
    (void)msgid;
    (void)p_param;
}

static void app_ble_adv_msg_handler(enum app_adv_mode adv_mode)
{
    s_adv_mode = (int)adv_mode;
    if (logctl_enabled()) {
        printf("[ble] adv mode %d\r\n", (int)adv_mode);
    }

    if (adv_mode == APP_ADV_MODE_STOP) {
        if (ns_ble_slave_connection_num() < s_max_slave) {
            ns_ble_adv_start();
        }
    }
}

static void app_ble_msg_handler(struct ble_msg_t const *p_ble_msg)
{
    s_slave_num = (int)ns_ble_slave_connection_num();
    s_master_num = (int)ns_ble_master_connection_num();
    hub_business_link(s_slave_num > 0, s_fob_count > 0, s_smoke_count > 0);

    switch (p_ble_msg->msg_id) {
    case APP_BLE_OS_READY:
        printf("[ble] stack ready, start adv\r\n");
        ns_ble_adv_start();
        ns_ble_start_scan();
        s_scan_on = true;
        s_scan_start_ms = tick_ms();
        break;

    case APP_BLE_GAP_CONNECTED:
    {
        const struct gapc_connection_req_ind *ind = p_ble_msg->msg.p_connection_ind;
        uint8_t role = (ind != NULL) ? ind->role : ROLE_SLAVE;

        if (logctl_enabled()) {
            printf("[ble] connected role=%s (slave=%u master=%u)\r\n",
                   (role == ROLE_MASTER) ? "master" : "slave",
                   (unsigned)ns_ble_slave_connection_num(),
                   (unsigned)ns_ble_master_connection_num());
        }

        if (role == ROLE_MASTER) {
            uint8_t conidx = app_env.conidx;
            uint8_t kind = s_target_kind;

            if (conidx == GAP_INVALID_CONIDX || conidx >= APP_CON_IDX_MAX) {
                conidx = ns_ble_get_conidx_by_role(ROLE_MASTER);
            }
            if (kind == FOB_KIND_FOB) {
                s_fob_count++;
            } else if (kind == FOB_KIND_SMOKE) {
                s_smoke_count++;
            }
            if (kind >= FOB_KIND_FOB && kind <= FOB_KIND_SMOKE &&
                conidx < APP_CON_IDX_MAX) {
                s_conn_active[conidx] = true;
                s_conn_kind[conidx] = kind;
                s_conn_conhdl[conidx] = app_env.conn_env[conidx].conhdl;
            }
            s_link_state = LINK_CONNECTED;
            s_link_t = tick_ms();
            fob_central_link_added(conidx, kind);
        } else {
            ns_ble_active_rssi(1000U);   /* 手机连接后每 1s 取一次 RSSI */
        }
        /* 连接建立后由 Hub 主动发起 MTU 交换（init 阶段没有 conidx，调了无效） */
        ns_ble_mtu_set(247U);
        hub_business_link(s_slave_num > 0, s_fob_count > 0, s_smoke_count > 0);
        break;
    }

    case APP_BLE_GAP_DISCONNECTED:
    {
        const struct gapc_disconnect_ind *d = p_ble_msg->msg.p_disconnect_ind;
        uint16_t conhdl = (d != NULL) ? d->conhdl : 0U;
        uint8_t i;

        if (logctl_enabled()) {
            printf("[ble] disconnected (conhdl=%u)\r\n", (unsigned)conhdl);
        }

        /* 用连接句柄找到是哪一路 master（多把 Fob / Smoke） */
        for (i = 0U; i < APP_CON_IDX_MAX; i++) {
            if (s_conn_active[i] && s_conn_conhdl[i] == conhdl) {
                uint8_t kind = s_conn_kind[i];

                if (logctl_enabled()) {
                    printf("[ble] %s link lost (conidx=%u)\r\n",
                           (kind == FOB_KIND_FOB) ? "Fob" : "Smoke",
                           (unsigned)i);
                }
                s_conn_active[i] = false;
                s_conn_kind[i] = 0U;
                s_conn_conhdl[i] = 0U;
                if (kind == FOB_KIND_FOB && s_fob_count > 0U) {
                    s_fob_count--;
                } else if (kind == FOB_KIND_SMOKE && s_smoke_count > 0U) {
                    s_smoke_count--;
                }
                fob_central_link_removed(i);
                s_link_state = LINK_IDLE;
                s_target_kind = 0U;
                s_link_retry_ms = tick_ms() + LINK_RETRY_MS;
                s_scan_next_ms = tick_ms();
                break;
            }
        }

        if (s_slave_num == 0) {
            app_env.rssi_intv = 0U;
            rd91_dp_set_rssi(0);
            hub_app_clear_notify();
        }
        /* 手机断开后 SDK 不一定会回调 APP_ADV_MODE_STOP，主动补开广播 */
        if (s_slave_num < (int)s_max_slave) {
            ns_ble_adv_start();
        }
        hub_business_link(s_slave_num > 0, s_fob_count > 0, s_smoke_count > 0);
        break;
    }

    case APP_BLE_GAP_RSSI_IND:
    {
        int8_t rssi = (int8_t)p_ble_msg->msg.p_gapc_rssi->rssi;
        static const uint8_t rssi_dps[] = { 0x0AU, 0x10U };
        static uint32_t last_report_ms;

        if (rssi >= 0) {
            break;      /* 控制器偶发非法正值，丢弃，避免手机显示 +20dBm */
        }
        rd91_dp_set_rssi(rssi);
        /* 串口不再刷 RSSI，改成按 3s 节流上报到手机 cmd6 */
        if ((uint32_t)(tick_ms() - last_report_ms) >= 3000U) {
            last_report_ms = tick_ms();
            apr_proto_send_dps(rssi_dps, sizeof(rssi_dps));
        }
        break;
    }

    default:
        break;
    }

    log_link_counts();
}

static void app_ble_gap_params_init(void)
{
    struct ns_gap_params_t dev_info = {0};
    uint8_t *p_mac = SystemGetMacAddr();

    if (p_mac != NULL) {
        memcpy(dev_info.mac_addr.addr, p_mac, BD_ADDR_LEN);
    } else {
        memcpy(dev_info.mac_addr.addr, "\x01\x02\x03\x0C\x0D\x06", BD_ADDR_LEN);
    }
    dev_info.mac_addr.addr[5] |= 0xC0;
    dev_info.mac_addr_type = GAPM_STATIC_ADDR;
    dev_info.appearance    = 0;
    dev_info.dev_role      = GAP_ROLE_ALL;

    printf("[ble] mac %02X:%02X:%02X:%02X:%02X:%02X (%s)\r\n",
           dev_info.mac_addr.addr[5], dev_info.mac_addr.addr[4],
           dev_info.mac_addr.addr[3], dev_info.mac_addr.addr[2],
           dev_info.mac_addr.addr[1], dev_info.mac_addr.addr[0],
           (p_mac != NULL) ? "OTP" : "fallback");

    dev_info.dev_name_len = sizeof(CUSTOM_DEVICE_NAME) - 1;
    memcpy(dev_info.dev_name, CUSTOM_DEVICE_NAME, dev_info.dev_name_len);

    dev_info.dev_conn_param.intv_min = MSECS_TO_UNIT(MIN_CONN_INTERVAL, MSECS_UNIT_1_25_MS);
    dev_info.dev_conn_param.intv_max = MSECS_TO_UNIT(MAX_CONN_INTERVAL, MSECS_UNIT_1_25_MS);
    dev_info.dev_conn_param.latency  = SLAVE_LATENCY;
    dev_info.dev_conn_param.time_out = MSECS_TO_UNIT(CONN_SUP_TIMEOUT, MSECS_UNIT_10_MS);
    dev_info.conn_param_update_delay = FIRST_CONN_PARAMS_UPDATE_DELAY;

    ns_ble_gap_init(&dev_info);
}

static void app_ble_adv_init(void)
{
    struct ns_adv_params_t user_adv = {0};

    user_adv.adv_data_len = CUSTOM_USER_ADVERTISE_DATA_LEN;
    memcpy(user_adv.adv_data, CUSTOM_USER_ADVERTISE_DATA, CUSTOM_USER_ADVERTISE_DATA_LEN);

    user_adv.scan_rsp_data_len = CUSTOM_USER_ADV_SCNRSP_DATA_LEN;
    if (user_adv.scan_rsp_data_len != 0U) {
        memcpy(user_adv.scan_rsp_data, CUSTOM_USER_ADV_SCNRSP_DATA, user_adv.scan_rsp_data_len);
    }

    user_adv.attach_appearance = false;
    user_adv.attach_name       = false;   /* 名字已写进 adv data */
    user_adv.ex_adv_enable     = false;
    user_adv.adv_phy           = PHY_1MBPS_VALUE;

    user_adv.directed_adv.enable = false;

    user_adv.fast_adv.enable   = true;
    user_adv.fast_adv.duration = CUSTOM_ADV_FAST_DURATION;
    user_adv.fast_adv.adv_intv = CUSTOM_ADV_FAST_INTERVAL;

    user_adv.slow_adv.enable   = true;
    user_adv.slow_adv.duration = CUSTOM_ADV_SLOW_DURATION;
    user_adv.slow_adv.adv_intv = CUSTOM_ADV_SLOW_INTERVAL;

    user_adv.ble_adv_msg_handler = app_ble_adv_msg_handler;

    ns_ble_adv_init(&user_adv);
}

/* 当前连接手机 + Fob/Smoke central 连接视为授权，不计入近距数量 */
static bool near_is_authorized(const struct gap_bdaddr *a)
{
    uint8_t i;

    if (a == NULL) {
        return false;
    }
    if (a->addr_type == app_env.peer_addr_type &&
        memcmp(a->addr.addr, app_env.peer_addr.addr, 6U) == 0) {
        return true;
    }
    for (i = 0U; i < APP_CON_IDX_MAX; i++) {
        if (app_env.conn_env[i].role == ROLE_MASTER &&
            a->addr_type == app_env.conn_env[i].peer_addr_type &&
            memcmp(a->addr.addr, app_env.conn_env[i].peer_addr.addr, 6U) == 0) {
            return true;
        }
    }
    return false;
}

static void near_update_dp(void)
{
    uint8_t cnt = 0U;
    uint8_t i;

    for (i = 0U; i < NEAR_MAX; i++) {
        if (s_near[i].last_ms != 0U) {
            cnt++;
        }
    }
    if (cnt != s_near_cnt) {
        s_near_cnt = cnt;
        if (rd91_dp_set_near_cnt(cnt)) {
            s_near_pending = true;     /* 限速后由 ble_app_poll 上报 */
        }
    }
}

/* 在广播/扫描响应数据里找名字前缀 */
static bool adv_name_has_prefix(const uint8_t *data, uint8_t len,
                                const char *prefix)
{
    uint8_t i = 0U;
    size_t plen = strlen(prefix);

    if (data == NULL) {
        return false;
    }
    while ((uint16_t)i + 2U <= len) {
        uint8_t alen = data[i];
        uint8_t type = data[i + 1U];

        if (alen < 1U || (uint16_t)i + 1U + alen > len) {
            break;
        }
        if ((type == 0x08U || type == 0x09U) &&
            (uint16_t)(alen - 1U) >= plen &&
            memcmp(&data[i + 2U], prefix, plen) == 0) {
            return true;
        }
        i = (uint8_t)(i + 1U + alen);
    }
    return false;
}

static void app_ble_scan_data_handler(struct gapm_ext_adv_report_ind const *p_param)
{
    const uint8_t *addr;
    uint8_t type;
    int8_t rssi;
    uint8_t i;
    uint8_t slot = NEAR_MAX;
    uint32_t now;

    if (p_param == NULL) {
        return;
    }

    addr = p_param->trans_addr.addr.addr;
    type = p_param->trans_addr.addr_type;
    rssi = (int8_t)p_param->rssi;
    now  = tick_ms();

    /* 已连接的手机/钥匙/烟罐不再作为新目标，也不计入近场数量；
     * 必须先判断，否则已连接设备继续广播时会被重复连接 -> connect timeout */
    if (near_is_authorized(&p_param->trans_addr)) {
        return;
    }

    /* Fob/Smoke 优先：记住目标，由 ble_app_poll 发起连接 */
    if (s_link_state == LINK_IDLE && s_target_kind == 0U &&
        (int32_t)(now - s_link_retry_ms) >= 0) {
        uint8_t kind = FOB_KIND_NONE;
        if (adv_name_has_prefix(p_param->data, p_param->length, "APR-fob")) {
            kind = FOB_KIND_FOB;
        } else if (adv_name_has_prefix(p_param->data, p_param->length, "APR-smk") ||
                   adv_name_has_prefix(p_param->data, p_param->length, "APR-smoke")) {
            kind = FOB_KIND_SMOKE;
        }
        if (kind != FOB_KIND_NONE) {
            uint8_t total = (uint8_t)(s_fob_count + s_smoke_count);
            bool already = false;

            if (kind == FOB_KIND_FOB) {
                already = (total >= s_max_master);
            } else {
                already = (s_smoke_count > 0U) || (total >= s_max_master);
            }
            if (!already) {
                memcpy(s_target_addr, addr, 6U);
                s_target_type = type;
                s_target_kind = kind;
                if (logctl_enabled()) {
                    printf("[ble] found %s %02X%02X%02X%02X%02X%02X type=%u rssi=%d\r\n",
                           (kind == FOB_KIND_FOB) ? "Fob" : "Smoke",
                           addr[5], addr[4], addr[3], addr[2], addr[1], addr[0],
                           (unsigned)type, (int)rssi);
                }
            }
        }
    }

    for (i = 0U; i < NEAR_MAX; i++) {
        if (s_near[i].last_ms != 0U &&
            s_near[i].type == type &&
            memcmp(s_near[i].addr, addr, 6U) == 0) {
            slot = i;
            break;
        }
    }

    if (rssi < NEAR_RSSI_2M) {
        if (slot != NEAR_MAX) {
            s_near[slot].last_ms = 0U;
            near_update_dp();
        }
        return;
    }

    if (slot == NEAR_MAX) {
        for (i = 0U; i < NEAR_MAX; i++) {
            if (s_near[i].last_ms == 0U) {
                slot = i;
                break;
            }
        }
        if (slot == NEAR_MAX) {
            slot = 0U;
            for (i = 1U; i < NEAR_MAX; i++) {
                if (s_near[i].last_ms < s_near[slot].last_ms) {
                    slot = i;
                }
            }
        }
        memcpy(s_near[slot].addr, addr, 6U);
        s_near[slot].type = type;
    }

    s_near[slot].last_ms = now;
    s_near[slot].rssi = rssi;
    near_update_dp();
}

static void app_ble_scan_state_handler(enum scan_state_t state)
{
    (void)state;
}

static void app_ble_scan_init(void)
{
    struct ns_scan_params_t init = {0};
    /* 永不匹配的地址：让 SDK 的自动连接分支不触发；
     * 扫描回调仍然能收到所有广播，供近场统计和 Fob/Smoke 识别用 */
    static const uint8_t k_no_match_addr[6] =
        { 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU };

    init.type               = SCAN_PARAM_TYPE;
    init.scan_enable        = 0U;
    init.connect_enable     = false;
    init.prop_active_enable = true;
    init.dup_filt_pol       = SCAN_PARAM_DUP_FILT_POL;
    init.scan_intv          = SCAN_PARAM_INTV;
    init.scan_wd            = SCAN_PARAM_WD;
    init.duration           = 0U;
    init.period             = 0U;
    init.ble_scan_data_handler  = app_ble_scan_data_handler;
    init.ble_scan_state_handler = app_ble_scan_state_handler;
    init.filter_type        = SCAN_FILTER_BY_ADDRESS;
    init.filter_data        = (uint8_t *)k_no_match_addr;

    ns_ble_scan_init(&init);
}

void ble_app_init(void)
{
    struct ns_stack_cfg_t app_handler = {0};

    app_handler.ble_msg_handler  = app_ble_msg_handler;
    app_handler.user_msg_handler = app_user_msg_handler;

    ns_ble_stack_init(&app_handler);
    app_ble_gap_params_init();
    app_ble_adv_init();
    app_ble_scan_init();
    s_near_report_ms = tick_ms();

    ns_ble_add_prf_func_register(hub_app_add);
    fob_central_register();
    /* 广播在 APP_BLE_OS_READY 里启动：初始化阶段协议栈还没就绪，
     * 这里调用会被拒绝（GAPM status 66/64）。 */
    printf("[ble] init: name=%s, service=FFF0, adv_len=%u\r\n",
           CUSTOM_DEVICE_NAME, (unsigned)CUSTOM_USER_ADVERTISE_DATA_LEN);
}

int ble_app_adv_mode(void)
{
    return s_adv_mode;
}

int ble_app_slave_num(void)
{
    s_slave_num = (int)ns_ble_slave_connection_num();
    return s_slave_num;
}

int ble_app_master_num(void)
{
    s_master_num = (int)ns_ble_master_connection_num();
    return s_master_num;
}

int ble_app_mtu(void)
{
    return (int)app_env.max_mtu;
}

int ble_app_link_state(void)
{
    return (int)s_link_state;
}

int ble_app_link_target(void)
{
    return (int)s_target_kind;
}

int ble_app_fob_count(void)
{
    return (int)s_fob_count;
}

int ble_app_smoke_count(void)
{
    return (int)s_smoke_count;
}

int ble_app_max_master(void)
{
    return (int)s_max_master;
}

int ble_app_max_slave(void)
{
    return (int)s_max_slave;
}

bool ble_app_set_role_max(uint8_t master, uint8_t slave)
{
    if (master < 1U || slave < 1U ||
        master > (uint8_t)APP_CON_IDX_MAX || slave > (uint8_t)APP_CON_IDX_MAX ||
        (uint16_t)master + slave > (uint16_t)APP_CON_IDX_MAX) {
        return false;
    }
    s_max_master = master;
    s_max_slave = slave;
    printf("[ble] role max: master=%u slave=%u total=%u\r\n",
           (unsigned)master, (unsigned)slave, (unsigned)(master + slave));
    if (s_slave_num < (int)s_max_slave) {
        ns_ble_adv_start();
    }
    return true;
}

void ble_app_disconnect_fob(void)
{
    uint8_t i;
    bool any = false;

    for (i = 0U; i < APP_CON_IDX_MAX; i++) {
        struct gapc_disconnect_cmd *cmd;

        if (!s_conn_active[i] || s_conn_kind[i] != FOB_KIND_FOB) {
            continue;
        }
        cmd = KE_MSG_ALLOC(GAPC_DISCONNECT_CMD,
                           KE_BUILD_ID(TASK_GAPC, i), TASK_APP,
                           gapc_disconnect_cmd);
        cmd->operation = GAPC_DISCONNECT;
        cmd->reason    = CO_ERROR_REMOTE_USER_TERM_CON;
        ke_msg_send(cmd);
        any = true;
        printf("[ble] pair: disconnect Fob conidx=%u\r\n", (unsigned)i);
    }

    if (!any) {
        printf("[ble] pair: Fob not connected\r\n");
    }
}

void ble_app_poll(void)
{
    uint32_t now = tick_ms();
    uint8_t i;
    bool changed = false;
    static uint32_t s_adv_retry_ms;

    fob_central_poll();

    /* 兜底：手机数没满但广播被 SDK 停了，2s 内补开一次 */
    if (s_adv_mode >= 0 && s_slave_num < (int)s_max_slave &&
        (int32_t)(now - s_adv_retry_ms) >= 0) {
        s_adv_retry_ms = now + 2000U;
        ns_ble_adv_start();
    }

    for (i = 0U; i < NEAR_MAX; i++) {
        if (s_near[i].last_ms != 0U &&
            (uint32_t)(now - s_near[i].last_ms) > NEAR_EXPIRE_MS) {
            s_near[i].last_ms = 0U;
            changed = true;
        }
    }
    if (changed) {
        near_update_dp();
    }

    /* 近场数量变化：限速上报，只发 alert_bitmap + near_unauth_cnt */
    if (s_near_pending &&
        (uint32_t)(now - s_near_report_ms) >= NEAR_REPORT_MIN_MS) {
        static const uint8_t near_dps[] = { 0x09U, 0x11U };
        s_near_pending = false;
        s_near_report_ms = now;
        apr_proto_send_dps(near_dps, 2U);
    }

    /* Fob/Smoke 连接状态机 */
    switch (s_link_state) {
    case LINK_IDLE:
        if (s_target_kind != 0U) {
            if (s_scan_on) {
                ns_ble_stop_scan();
                ns_ble_delete_scan();
                s_scan_on = false;
            }
            s_link_t = now;
            s_link_state = LINK_WAIT_DELETE;
            if (logctl_enabled()) {
                printf("[ble] scan stopped, init in %ums\r\n",
                       (unsigned)LINK_DELETE_WAIT_MS);
            }
        }
        break;

    case LINK_WAIT_DELETE:
        if ((uint32_t)(now - s_link_t) >= LINK_DELETE_WAIT_MS) {
            ns_ble_start_init(s_target_addr, s_target_type);
            s_link_t = now;
            s_link_state = LINK_CONNECTING;
            if (logctl_enabled()) {
                printf("[ble] connecting %02X%02X%02X%02X%02X%02X type=%u kind=%u\r\n",
                       s_target_addr[5], s_target_addr[4], s_target_addr[3],
                       s_target_addr[2], s_target_addr[1], s_target_addr[0],
                       (unsigned)s_target_type, (unsigned)s_target_kind);
            }
        }
        break;

    case LINK_CONNECTING:
        if ((uint32_t)(now - s_link_t) >= LINK_CONNECT_TIMEOUT_MS) {
            printf("[ble] connect timeout %s %02X%02X%02X%02X%02X%02X type=%u, retry in %ums\r\n",
                   (s_target_kind == FOB_KIND_FOB) ? "Fob" : "Smoke",
                   s_target_addr[5], s_target_addr[4], s_target_addr[3],
                   s_target_addr[2], s_target_addr[1], s_target_addr[0],
                   (unsigned)s_target_type, (unsigned)LINK_RETRY_MS);
            ns_ble_stop_init();
            ns_ble_delete_init();
            s_link_state = LINK_IDLE;
            s_target_kind = 0U;
            s_link_retry_ms = now + LINK_RETRY_MS;
            s_scan_next_ms = now;
        }
        break;

    case LINK_CONNECTED:
        /* 留 500ms 给 profile 发现，然后回到扫描，继续找另一路 */
        if ((uint32_t)(now - s_link_t) >= LINK_SETTLE_MS) {
            s_link_state = LINK_IDLE;
            s_target_kind = 0U;
            s_scan_next_ms = now;
        }
        break;

    default:
        break;
    }

    if (s_link_state != LINK_IDLE) {
        return;
    }

    if (s_scan_on) {
        if ((uint32_t)(now - s_scan_start_ms) >= 1000U) {
            ns_ble_stop_scan();
            ns_ble_delete_scan();
            s_scan_on = false;
            /* 有近距设备：1s 后马上再扫；没有：退到 3s */
            s_scan_next_ms = now + ((s_near_cnt > 0U) ? 0U : 3000U);
        }
    } else if ((int32_t)(now - s_scan_next_ms) >= 0) {
        ns_ble_start_scan();
        s_scan_on = true;
        s_scan_start_ms = now;
    }
}
