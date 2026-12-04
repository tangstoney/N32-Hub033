/**
 * @file    fob_central.c
 * @brief   两路 GATTC APR 客户端（Fob + Smoke 并行）
 *
 * 每个连接自己维护：服务句柄、FFF1/FFF2 句柄、CCCD、A6 重组、APR seq。
 * 服务发现用 GATTC_SDP_SVC_DISC_CMD（0xFFF0），响应 GATTC_SDP_SVC_IND
 * 里已经带完整属性表，不用再逐条发现。
 */
#include <stdio.h>
#include <string.h>

#include "rwip_config.h"
#include "co_utils.h"
#include "attm.h"
#include "gapm_task.h"
#include "gattc_task.h"
#include "ke_msg.h"
#include "ns_ble.h"
#include "prf.h"

#include "fob_central.h"
#include "proto_codec.h"
#include "apr_proto.h"
#include "rd91_dp.h"
#include "hub_business.h"
#include "tick.h"
#include "logctl.h"

#define APR_SVC_UUID        0xFFF0U
#define APR_CHAR_WRITE      0xFFF2U
#define APR_CHAR_NOTIFY     0xFFF1U
#define APR_CCCD_UUID       0x2902U
#define APR_SECRET_LEN      16U
#define APR_IDENT_LEN       24U
#define APR_SESS_MAX        FOB_SESSION_MAX
#define APR_HANDSHAKE_MS    800U

static const uint8_t k_apr_secret[APR_SECRET_LEN] =
{
    0x3B, 0x7E, 0x1D, 0x9A, 0x5C, 0x04, 0xF2, 0x8E,
    0x6D, 0x8B, 0x0A, 0x47, 0xC2, 0xF9, 0xE5, 0x13
};

typedef struct
{
    bool     used;
    bool     ready;
    uint8_t  conidx;
    uint8_t  kind;
    uint8_t  seq;
    uint8_t  stage;          /* 1=等 cmd0, 2=等 cmd3, 3=已发 cmd4 */
    uint32_t stage_ms;
    uint16_t svc_start;
    uint16_t svc_end;
    uint16_t h_write;
    uint16_t h_notify;
    uint16_t h_ccc;
    uint8_t  last_batt;
    uint8_t  last_fog;
    uint8_t  last_alert;
    uint8_t  last_cmd;
    uint8_t  last_seq;
    uint8_t  last_dpid;
    uint8_t  last_val;
    uint8_t  last_evt_idx;
    uint32_t rx_frames;
    proto_a6_rx_t rx;
} apr_sess_t;

static apr_sess_t s_sess[APR_SESS_MAX];

static uint16_t uuid16_of(const uint8_t *uuid, uint8_t len)
{
    if (uuid == NULL || len != 2U) {
        return 0U;
    }
    return (uint16_t)(uuid[0] | ((uint16_t)uuid[1] << 8));
}

static apr_sess_t *sess_by_conidx(uint8_t conidx)
{
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].conidx == conidx) {
            return &s_sess[i];
        }
    }
    return NULL;
}

static apr_sess_t *sess_by_handle(uint16_t handle)
{
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].ready &&
            s_sess[i].h_notify == handle) {
            return &s_sess[i];
        }
    }
    return NULL;
}

static apr_sess_t *sess_discovering(void)
{
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].h_write == ATT_INVALID_HANDLE) {
            return &s_sess[i];
        }
    }
    return NULL;
}

static uint16_t sess_mtu(const apr_sess_t *s)
{
    uint16_t mtu = 23U;

    if (s->conidx < APP_CON_IDX_MAX) {
        mtu = app_env.conn_env[s->conidx].max_mtu;
    }
    return (mtu >= 23U) ? mtu : 23U;
}

static void gattc_write(apr_sess_t *s, uint16_t handle,
                        const uint8_t *value, uint16_t len, uint8_t operation)
{
    struct gattc_write_cmd *req;

    if (handle == ATT_INVALID_HANDLE) {
        return;
    }
    req = KE_MSG_ALLOC_DYN(GATTC_WRITE_CMD,
                           KE_BUILD_ID(TASK_GATTC, s->conidx), TASK_APP,
                           gattc_write_cmd, len);
    req->operation   = operation;
    req->auto_execute = true;
    req->handle      = handle;
    req->offset      = 0U;
    req->cursor      = 0U;
    req->length      = len;
    memcpy(req->value, value, len);
    ke_msg_send(req);
}

static void sess_send_a6(apr_sess_t *s, const uint8_t *a5, uint16_t a5_len)
{
    uint16_t off = 0U;
    uint16_t frag = (uint16_t)(sess_mtu(s) - 6U);
    uint8_t sn = 0U;
    uint8_t pkt[PROTO_A6_MAX_PACKET];

    while (off < a5_len) {
        uint16_t chunk = (uint16_t)(a5_len - off);
        bool last;
        uint16_t pkt_len;

        if (chunk > frag) {
            chunk = frag;
        }
        last = ((uint16_t)(off + chunk) >= a5_len);
        pkt_len = proto_a6_wrap(&a5[off], chunk,
                                (uint8_t)(sn | (last ? 0x80U : 0x00U)),
                                pkt, sizeof(pkt));
        if (pkt_len == 0U) {
            break;
        }
        gattc_write(s, s->h_write, pkt, pkt_len, GATTC_WRITE_NO_RESPONSE);
        off = (uint16_t)(off + chunk);
        sn++;
    }
}

static void sess_send_a5(apr_sess_t *s, uint8_t cmd,
                         const uint8_t *payload, uint8_t len)
{
    uint8_t a5[PROTO_A5_MAX];
    uint16_t a5_len = 0U;

    if (!s->ready) {
        return;
    }
    if (!proto_a5_encode(s->seq, cmd, payload, len, a5, sizeof(a5), &a5_len)) {
        return;
    }
    if (logctl_enabled()) {
        printf("[fob] k%u tx cmd=0x%02X seq=%u len=%u\r\n",
               (unsigned)s->kind, (unsigned)cmd, (unsigned)s->seq,
               (unsigned)len);
    }
    sess_send_a6(s, a5, a5_len);
    s->seq++;
    if (s->seq == 0U) {
        s->seq = 1U;
    }
}

static void sess_send_dp(apr_sess_t *s, uint8_t dpid, uint8_t value)
{
    uint8_t tlv[3];

    tlv[0] = dpid;
    tlv[1] = 0x02U;          /* len = dpid 之后的 2 字节：len + value */
    tlv[2] = value;
    if (logctl_enabled()) {
        printf("[fob] k%u dp 0x%02X=%u\r\n",
               (unsigned)s->kind, (unsigned)dpid, (unsigned)value);
    }
    sess_send_a5(s, 0x05U, tlv, sizeof(tlv));
}

static void sess_start(apr_sess_t *s)
{
    uint8_t p[APR_IDENT_LEN] =
    {
        0x78, 0x56, 0x34, 0x12,                 /* nonce */
        0x40, 0x4D, 0xF8, 0x6A,                 /* unix */
        '+', '0', '8', ':', '0', '0',           /* +08:00 */
        'A', 'P', 'R', '-', 'd', 'e', 'b', 'u', 'g', '0'
    };

    sess_send_a5(s, 0x00U, p, sizeof(p));
    s->stage = 1U;
    s->stage_ms = tick_ms();
}

static bool sess_map_dp(apr_sess_t *s, uint8_t dpid,
                        const uint8_t *v, uint8_t vlen)
{
    uint8_t val = (vlen > 0U) ? v[0] : 0U;
    bool changed = false;

    s->last_dpid = dpid;
    s->last_val = val;

    if (s->kind == FOB_KIND_FOB) {
        switch (dpid) {
        case 0x01U:
            if (val != s->last_batt) {
                s->last_batt = val;
                changed = true;
            }
            rd91_dp_set_fob_batt(val);
            break;
        case 0x03U:
            if (val >= 1U && val <= 5U) {
                hub_business_fob_btn(val);
                changed = true;
            }
            break;
        case 0x04U:
            if ((rd91_dp_arm() ? 1U : 0U) != (val ? 1U : 0U)) {
                rd91_dp_set_arm(val != 0U);
                changed = true;
            }
            break;
        case 0x05U: rd91_dp_set_fob_fw(v); break;
        default: break;
        }
    } else if (s->kind == FOB_KIND_SMOKE) {
        switch (dpid) {
        case 0x01U:
            if (val != s->last_batt) {
                s->last_batt = val;
                changed = true;
            }
            rd91_dp_set_smoke_batt(val);
            break;
        case 0x02U:
            if ((rd91_dp_arm() ? 1U : 0U) != (val ? 1U : 0U)) {
                rd91_dp_set_arm(val != 0U);
                changed = true;
            }
            break;
        case 0x03U: {
            bool had_fault = rd91_dp_fog_fault();
            if (val != s->last_fog) {
                s->last_fog = val;
                changed = true;
            }
            rd91_dp_set_fog_state(val);
            hub_business_smoke_fog_state(val);
            if (had_fault) {
                changed = true;    /* fault 清除也要上报手机 */
            }
            break;
        }
        case 0x04U:
            if (val != s->last_alert) {
                s->last_alert = val;
                changed = true;
            }
            rd91_dp_set_smoke_alert(val);
            break;
        case 0x05U: rd91_dp_set_smoke_fw(v); break;
        default: break;
        }
    }
    return changed;
}

static void sess_on_cmd6(apr_sess_t *s, const uint8_t *p, uint8_t len)
{
    uint8_t i = 0U;
    bool changed = false;
    static const uint8_t fob_dps[] = { 0x03U, 0x0CU, 0x13U };
    static const uint8_t smoke_dps[] = { 0x03U, 0x06U, 0x0DU, 0x0FU, 0x2AU };

    while ((uint16_t)i + 2U <= len) {
        uint8_t dpid = p[i];
        uint8_t tlen = p[i + 1U];

        if (tlen < 1U || (uint16_t)i + 1U + tlen > len) {
            break;
        }
        changed |= sess_map_dp(s, dpid, &p[i + 2U], (uint8_t)(tlen - 1U));
        i = (uint8_t)(i + 1U + tlen);
    }

    if (!changed) {
        return;
    }
    if (s->kind == FOB_KIND_FOB) {
        apr_proto_send_dps(fob_dps, sizeof(fob_dps));
    } else if (s->kind == FOB_KIND_SMOKE) {
        apr_proto_send_dps(smoke_dps, sizeof(smoke_dps));
    }
}

static void sess_on_a5(apr_sess_t *s, const uint8_t *a5, uint16_t a5_len)
{
    uint8_t seq;
    uint8_t cmd;
    const uint8_t *p;
    uint8_t plen;

    if (!proto_a5_decode(a5, a5_len, &seq, &cmd, &p, &plen)) {
        return;
    }
    s->rx_frames++;
    s->last_cmd = cmd;
    s->last_seq = seq;

    /* 握手/应答类命令在 log on 时打印，cmd6 周期上报不打 */
    if (logctl_enabled() && cmd != 0x86U) {
        printf("[fob] k%u rx cmd=0x%02X seq=%u len=%u\r\n",
               (unsigned)s->kind, (unsigned)cmd, (unsigned)seq,
               (unsigned)plen);
    }

    switch (cmd) {
    case 0x80U:   /* cmd0 应答 -> cmd3 */
        s->stage = 2U;
        s->stage_ms = tick_ms();
        sess_send_a5(s, 0x03U, k_apr_secret, APR_SECRET_LEN);
        break;
    case 0x83U: { /* cmd3 应答 -> cmd4 读全部 */
        uint8_t cnt = 0U;
        s->stage = 3U;
        s->stage_ms = tick_ms();
        sess_send_a5(s, 0x04U, &cnt, 1U);
        break;
    }
    case 0x84U:   /* cmd4 应答 */
    case 0x86U:   /* cmd6 上报 */
        sess_on_cmd6(s, p, plen);
        break;
    default:
        break;
    }
}

static void sess_on_a6(apr_sess_t *s, const uint8_t *pkt, uint16_t len)
{
    const uint8_t *a5 = NULL;
    uint16_t a5_len = 0U;
    bool err = false;

    if (proto_a6_rx_feed(&s->rx, pkt, len, tick_ms(), &a5, &a5_len, &err)) {
        sess_on_a5(s, a5, a5_len);
    } else if (err && logctl_enabled()) {
        printf("[fob] k%u bad A6\r\n", (unsigned)s->kind);
    }
}

/* ---------------- GATTC 消息 ---------------- */

static int gattc_svc_ind_handler(ke_msg_id_t const msgid,
                                 struct gattc_sdp_svc_ind const *ind,
                                 ke_task_id_t const dest_id,
                                 ke_task_id_t const src_id)
{
    apr_sess_t *s;
    uint8_t conidx = KE_IDX_GET(src_id);
    uint16_t n;
    uint16_t i;
    bool in_notify_char = false;

    (void)msgid;
    (void)dest_id;

    s = sess_by_conidx(conidx);
    if (s == NULL) {
        s = sess_discovering();
    }
    if (s == NULL) {
        return KE_MSG_CONSUMED;
    }

    s->svc_start = ind->start_hdl;
    s->svc_end   = ind->end_hdl;
    s->h_write   = ATT_INVALID_HANDLE;
    s->h_notify  = ATT_INVALID_HANDLE;
    s->h_ccc     = ATT_INVALID_HANDLE;

    n = (uint16_t)(ind->end_hdl - ind->start_hdl);
    for (i = 0U; i < n; i++) {
        const union gattc_sdp_att_info *att = &ind->info[i];

        if (att->att_type == GATTC_SDP_ATT_CHAR) {
            uint16_t val_hdl = att->att_char.handle;
            uint16_t val_idx = (uint16_t)(val_hdl - ind->start_hdl - 1U);
            uint16_t uuid = 0U;

            in_notify_char = false;
            if (val_idx < n) {
                uuid = uuid16_of(ind->info[val_idx].att.uuid,
                                 ind->info[val_idx].att.uuid_len);
            }
            if (uuid == APR_CHAR_WRITE) {
                s->h_write = val_hdl;
            } else if (uuid == APR_CHAR_NOTIFY) {
                s->h_notify = val_hdl;
                in_notify_char = true;
            }
        } else if (att->att_type == GATTC_SDP_ATT_DESC && in_notify_char) {
            if (uuid16_of(att->att.uuid, att->att.uuid_len) == APR_CCCD_UUID) {
                s->h_ccc = (uint16_t)(ind->start_hdl + 1U + i);
            }
        }
    }

    if (s->h_write == ATT_INVALID_HANDLE || s->h_notify == ATT_INVALID_HANDLE ||
        s->h_ccc == ATT_INVALID_HANDLE) {
        printf("[fob] k%u svc lacks FFF1/FFF2/CCCD (w=%04X n=%04X c=%04X)\r\n",
               (unsigned)s->kind, (unsigned)s->h_write,
               (unsigned)s->h_notify, (unsigned)s->h_ccc);
        return KE_MSG_CONSUMED;
    }

    /* 通知事件注册到 TASK_APP */
    {
        struct gattc_reg_to_peer_evt_cmd *reg =
            KE_MSG_ALLOC(GATTC_REG_TO_PEER_EVT_CMD,
                         KE_BUILD_ID(TASK_GATTC, conidx), TASK_APP,
                         gattc_reg_to_peer_evt_cmd);
        reg->operation = GATTC_REGISTER;
        reg->start_hdl = s->svc_start;
        reg->end_hdl   = s->svc_end;
        ke_msg_send(reg);
    }

    /* 打开 FFF1 的 notify（CCCD=0x0001），随后发 cmd0 */
    {
        uint8_t ccc[2] = { 0x01U, 0x00U };
        gattc_write(s, s->h_ccc, ccc, 2U, GATTC_WRITE);
    }

    s->ready = true;
    if (logctl_enabled()) {
        printf("[fob] k%u ready svc=%04X-%04X w=%04X n=%04X c=%04X\r\n",
               (unsigned)s->kind, (unsigned)s->svc_start, (unsigned)s->svc_end,
               (unsigned)s->h_write, (unsigned)s->h_notify, (unsigned)s->h_ccc);
    }
    sess_start(s);

    return KE_MSG_CONSUMED;
}

static int gattc_event_ind_handler(ke_msg_id_t const msgid,
                                   struct gattc_event_ind const *ind,
                                   ke_task_id_t const dest_id,
                                   ke_task_id_t const src_id)
{
    apr_sess_t *s;
    uint8_t conidx = KE_IDX_GET(src_id);

    (void)msgid;
    (void)dest_id;

    s = sess_by_conidx(conidx);
    if (s == NULL) {
        s = sess_by_handle(ind->handle);
    }
    if (s == NULL || !s->ready) {
        return KE_MSG_CONSUMED;
    }
    s->last_evt_idx = conidx;
    sess_on_a6(s, ind->value, ind->length);

    return KE_MSG_CONSUMED;
}

static const struct ke_msg_handler fob_gattc_msg_handler_list[] =
{
    {GATTC_SDP_SVC_IND, (ke_msg_func_t)gattc_svc_ind_handler},
    {GATTC_EVENT_IND,   (ke_msg_func_t)gattc_event_ind_handler},
};

static const struct app_subtask_handlers fob_gattc_handlers =
    APP_HANDLERS(fob_gattc);

void fob_central_register(void)
{
    struct prf_task_t prf;

    memset(s_sess, 0, sizeof(s_sess));

    prf.prf_task_id      = TASK_ID_GATTC;
    prf.prf_task_handler = &fob_gattc_handlers;
    ns_ble_prf_task_register(&prf);
}

void fob_central_link_added(uint8_t conidx, uint8_t kind)
{
    apr_sess_t *s = NULL;
    uint8_t i;
    struct gattc_sdp_svc_disc_cmd *req;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (!s_sess[i].used) {
            s = &s_sess[i];
            break;
        }
    }
    if (s == NULL) {
        printf("[fob] no free session for conidx %u\r\n", (unsigned)conidx);
        return;
    }

    memset(s, 0, sizeof(*s));
    s->used = true;
    s->conidx = conidx;
    s->kind = kind;
    s->seq = 1U;
    s->last_batt = 0xFFU;      /* 首包上报一次 */
    s->last_fog = 0xFFU;
    s->last_alert = 0xFFU;
    s->h_write = ATT_INVALID_HANDLE;
    s->h_notify = ATT_INVALID_HANDLE;
    s->h_ccc = ATT_INVALID_HANDLE;
    proto_a6_rx_init(&s->rx);

    if (logctl_enabled()) {
        printf("[fob] discover FFF0, conidx=%u kind=%u\r\n",
               (unsigned)conidx, (unsigned)kind);
    }

    req = KE_MSG_ALLOC_DYN(GATTC_SDP_SVC_DISC_CMD,
                           KE_BUILD_ID(TASK_GATTC, conidx), TASK_APP,
                           gattc_sdp_svc_disc_cmd, ATT_UUID_16_LEN);
    req->operation = GATTC_SDP_DISC_SVC;
    req->start_hdl = ATT_1ST_REQ_START_HDL;
    req->end_hdl   = ATT_1ST_REQ_END_HDL;
    req->uuid_len  = ATT_UUID_16_LEN;
    co_write16p(&req->uuid[0], APR_SVC_UUID);
    ke_msg_send(req);
}

void fob_central_poll(void)
{
    uint32_t now = tick_ms();
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        apr_sess_t *s = &s_sess[i];

        if (!s->used || !s->ready ||
            (uint32_t)(now - s->stage_ms) < APR_HANDSHAKE_MS) {
            continue;
        }
        if (s->stage == 1U) {
            if (logctl_enabled()) {
                printf("[fob] k%u no cmd0 reply, send cmd3\r\n",
                       (unsigned)s->kind);
            }
            s->stage = 2U;
            s->stage_ms = now;
            sess_send_a5(s, 0x03U, k_apr_secret, APR_SECRET_LEN);
        } else if (s->stage == 2U) {
            uint8_t cnt = 0U;
            if (logctl_enabled()) {
                printf("[fob] k%u no cmd3 reply, send cmd4\r\n",
                       (unsigned)s->kind);
            }
            s->stage = 3U;
            s->stage_ms = now;
            sess_send_a5(s, 0x04U, &cnt, 1U);
        }
    }
}

void fob_central_link_removed(uint8_t conidx){
    apr_sess_t *s = sess_by_conidx(conidx);

    if (s != NULL) {
        if (logctl_enabled()) {
            printf("[fob] session gone, conidx=%u kind=%u\r\n",
                   (unsigned)conidx, (unsigned)s->kind);
        }
        memset(s, 0, sizeof(*s));
    }
}

bool fob_central_ready(uint8_t kind)
{
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].ready && s_sess[i].kind == kind) {
            return true;
        }
    }
    return false;
}

uint8_t fob_central_ready_count(void)
{
    uint8_t i;
    uint8_t n = 0U;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].ready) {
            n++;
        }
    }
    return n;
}

void fob_central_dump(void)
{
    uint8_t i;
    bool any = false;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        const apr_sess_t *s = &s_sess[i];

        if (!s->used) {
            continue;
        }
        any = true;
        printf("sess%u: kind=%u conidx=%u evt_idx=%u ready=%d stage=%u rx=%lu\r\n",
               (unsigned)i, (unsigned)s->kind, (unsigned)s->conidx,
               (unsigned)s->last_evt_idx, s->ready ? 1 : 0,
               (unsigned)s->stage, (unsigned long)s->rx_frames);
        printf("        last=cmd0x%02X seq=%u dp0x%02X=%u\r\n",
               (unsigned)s->last_cmd, (unsigned)s->last_seq,
               (unsigned)s->last_dpid, (unsigned)s->last_val);
    }
    if (!any) {
        printf("fob: no sessions\r\n");
    }
}

void fob_central_send_arm(bool on)
{
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].ready &&
            (s_sess[i].kind == FOB_KIND_FOB || s_sess[i].kind == FOB_KIND_SMOKE)) {
            sess_send_dp(&s_sess[i], 0x20U, on ? 1U : 0U);
        }
    }
}

void fob_central_send_fog(bool on)
{
    uint8_t i;

    for (i = 0U; i < APR_SESS_MAX; i++) {
        if (s_sess[i].used && s_sess[i].ready &&
            s_sess[i].kind == FOB_KIND_SMOKE) {
            sess_send_dp(&s_sess[i], 0x21U, on ? 1U : 0U);
        }
    }
}
