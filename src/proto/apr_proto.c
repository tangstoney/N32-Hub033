/**
 * @file    apr_proto.c
 * @brief   APR BLE 近场协议（Link-rules BLE 规范 v1.0）
 */
#include <stdio.h>
#include <string.h>

#include "apr_proto.h"
#include "proto_codec.h"
#include "hub_app.h"
#include "rd91_dp.h"
#include "hub_business.h"
#include "tick.h"
#include "logctl.h"
#include "ns_ble.h"

/* 调试万能身份（框架 2.3） */
static const uint8_t k_device_id[16] =
{
    0xE5, 0xD2, 0xA7, 0xC1, 0x9F, 0x4B, 0x4C, 0x38,
    0x8A, 0x62, 0xD0, 0xB3, 0xF7, 0xE9, 0xC2, 0x5A
};
static const uint8_t k_secret[16] =
{
    0x3B, 0x7E, 0x1D, 0x9A, 0x5C, 0x04, 0xF2, 0x8E,
    0x6D, 0x8B, 0x0A, 0x47, 0xC2, 0xF9, 0xE5, 0x13
};

#define APR_PRODUCT_ID      "debug0"
#define APR_CUSTOMER_ID     "DD0000"
#define APR_PLATFORM        0x01U
#define APR_FW_MAJOR        0x00U
#define APR_FW_MINOR        0x02U
#define APR_FW_PATCH        0x00U
#define APR_STATE           0x02U
#define APR_OTA_STATE       0x00U
#define APR_FRAG_MAX        241U    /* MTU 247 时 F = 247 - 6 */
#define APR_RSP_MAX         96U

static proto_a6_rx_t s_rx;
static bool          s_provisioned;
static bool          s_authed;
static uint8_t       s_report_seq;
static uint32_t      s_rx_frames;
static uint32_t      s_bad_frames;

/* 按协商 MTU 计算 A6 data 长度 F = MTU - 6；最低 23，最高 247 */
static uint16_t apr_frag_size(void)
{
    uint16_t mtu = app_env.max_mtu;

    if (mtu < 23U) {
        mtu = 23U;
    }
    if (mtu > 247U) {
        mtu = 247U;
    }
    return (uint16_t)(mtu - 6U);
}

static void apr_put_pkt_hex(const uint8_t *pkt, uint16_t len)
{
    uint16_t i;

    printf("[apr] pkt %u:", (unsigned)len);
    for (i = 0U; i < len; i++) {
        printf(" %02X", pkt[i]);
    }
    printf("\r\n");
}

/* 发送一帧：A5 组帧 -> 按 F=17 分 A6 -> FFF1 notify */
static void apr_send(uint8_t seq, uint8_t cmd,
                     const uint8_t *payload, uint8_t payload_len)
{
    uint8_t  a5[PROTO_A5_MAX];
    uint16_t a5_len = 0U;
    uint16_t off = 0U;
    uint8_t  sn = 0U;
    uint8_t  pkt[APR_FRAG_MAX + 3U];
    uint16_t frag = apr_frag_size();

    /* 没有手机连接、或手机还没打开 FFF1 notify：不发 */
    if (!hub_app_notify_enabled() || ns_ble_slave_connection_num() == 0U) {
        static uint32_t s_last_skip_ms;
        uint32_t now = tick_ms();
        if (logctl_enabled() && (uint32_t)(now - s_last_skip_ms) >= 10000U) {
            s_last_skip_ms = now;
            printf("[apr] tx cmd=0x%02X skipped (no notify link)\r\n", cmd);
        }
        return;
    }

    if (!proto_a5_encode(seq, cmd, payload, payload_len,
                         a5, sizeof(a5), &a5_len)) {
        return;
    }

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
        if (logctl_enabled()) {
            apr_put_pkt_hex(pkt, pkt_len);
        }
        hub_app_notify(pkt, pkt_len);

        off = (uint16_t)(off + chunk);
        sn++;
    }

    printf("[apr] tx cmd=0x%02X seq=%u a5=%u t=%lums\r\n",
           cmd, (unsigned)seq, (unsigned)a5_len, (unsigned long)tick_ms());
}

/* 只打印、不发送（控制台给 nRF Connect 用） */
static void apr_print_frame(uint8_t seq, uint8_t cmd,
                            const uint8_t *payload, uint8_t payload_len)
{
    uint8_t  a5[PROTO_A5_MAX];
    uint16_t a5_len = 0U;
    uint16_t off = 0U;
    uint8_t  sn = 0U;
    uint8_t  pkt[APR_FRAG_MAX + 3U];
    uint16_t frag = apr_frag_size();

    if (!proto_a5_encode(seq, cmd, payload, payload_len,
                         a5, sizeof(a5), &a5_len)) {
        return;
    }

    printf("[apr] frame cmd=0x%02X seq=%u a5=%u, write these A6 packets to FFF2 in order:\r\n",
           cmd, (unsigned)seq, (unsigned)a5_len);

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
        apr_put_pkt_hex(pkt, pkt_len);

        off = (uint16_t)(off + chunk);
        sn++;
    }
}

static void apr_send_tlv_report(const dp_item_t *items, size_t cnt)
{
    uint8_t  tlv[DP_TLV_MAX];
    size_t   tlv_len = 0U;

    if (cnt == 0U) {
        return;
    }
    if (dp_tlv_encode(items, cnt, tlv, sizeof(tlv), &tlv_len) != DP_OK) {
        return;
    }
    apr_send(s_report_seq, 0x86U, tlv, (uint8_t)tlv_len);
    s_report_seq++;
    if (s_report_seq < 0x80U) {
        s_report_seq = 0x80U;
    }
}

void apr_proto_send_report(void)
{
    dp_item_t items[32];
    size_t n = rd91_dp_get_all(items, 32U);

    apr_send_tlv_report(items, n);
}

void apr_proto_send_dps(const uint8_t *dpids, uint8_t cnt)
{
    dp_item_t items[8];
    size_t n;

    if (dpids == NULL || cnt == 0U) {
        return;
    }
    n = rd91_dp_get_named(dpids, cnt, items, 8U);
    apr_send_tlv_report(items, n);
}

void apr_proto_send_event(uint8_t event_type)
{
    const uint8_t dpids[] = { 0x03U, 0x05U, 0x06U, 0x08U, 0x09U, 0x12U, 0x26U };
    dp_item_t items[8];
    size_t n;

    if (event_type < 1U || event_type > 4U) {
        return;
    }

    hub_business_event(event_type);   /* 手动事件 bypass auth_mode */
    n = rd91_dp_get_named(dpids, sizeof(dpids), items, 8U);
    apr_send_tlv_report(items, n);
}

static void apr_handle_cmd0(uint8_t seq, const uint8_t *p, uint8_t len)
{
    uint8_t rsp[38];

    if (len != 24U) {
        printf("[apr] cmd0 bad len %u\r\n", (unsigned)len);
        return;
    }

    rsp[0] = p[0];
    rsp[1] = p[1];
    rsp[2] = p[2];
    rsp[3] = p[3];
    memcpy(&rsp[4], k_device_id, 16U);
    memcpy(&rsp[20], APR_PRODUCT_ID, 6U);
    memcpy(&rsp[26], APR_CUSTOMER_ID, 6U);
    rsp[32] = APR_PLATFORM;
    rsp[33] = APR_FW_MAJOR;
    rsp[34] = APR_FW_MINOR;
    rsp[35] = APR_FW_PATCH;
    rsp[36] = APR_STATE;
    rsp[37] = APR_OTA_STATE;

    apr_send(seq, 0x80U, rsp, sizeof(rsp));
}

static void apr_handle_cmd2(uint8_t seq, const uint8_t *p, uint8_t len)
{
    uint8_t rsp[2] = { 0x00U, 0x00U };

    if (len != 16U) {
        rsp[1] = 0x01U;
        apr_send(seq, 0x82U, rsp, 2U);
        return;
    }

#if !RD91_APR_DEBUG
    if (memcmp(p, k_secret, 16U) != 0) {
        rsp[1] = 0x01U;
        apr_send(seq, 0x82U, rsp, 2U);
        return;
    }
#endif

    s_provisioned = true;
    s_authed = true;       /* 调试/首次配网后直接可用 */
    apr_send(seq, 0x82U, rsp, 2U);
}

static void apr_handle_cmd3(uint8_t seq, const uint8_t *p, uint8_t len)
{
    uint8_t rsp[1] = { 0x01U };

    if (len == 16U) {
#if RD91_APR_DEBUG
        (void)p;
        rsp[0] = 0x00U;
#else
        if (memcmp(p, k_secret, 16U) == 0) {
            rsp[0] = 0x00U;
        }
#endif
    }

    if (rsp[0] == 0x00U) {
        s_authed = true;
    }
    apr_send(seq, 0x83U, rsp, 1U);
}

static void apr_handle_cmd4(uint8_t seq, const uint8_t *p, uint8_t len)
{
    uint8_t  cnt;
    dp_item_t items[32];
    size_t   n = 0U;
    uint8_t  tlv[DP_TLV_MAX];
    size_t   tlv_len = 0U;

    if (len < 1U) {
        return;
    }
    cnt = p[0];
    if (cnt > 16U || len != (uint8_t)(1U + cnt)) {
        return;
    }

    if (cnt == 0U) {
        n = rd91_dp_get_all(items, 32U);
    } else {
        n = rd91_dp_get_named(&p[1], cnt, items, 32U);
    }

    if (n == 0U) {
        apr_send(seq, 0x84U, NULL, 0U);
        return;
    }
    if (dp_tlv_encode(items, n, tlv, sizeof(tlv), &tlv_len) != DP_OK) {
        return;
    }
    apr_send(seq, 0x84U, tlv, (uint8_t)tlv_len);
}

static void apr_handle_cmd5(uint8_t seq, const uint8_t *p, uint8_t len)
{
    dp_item_t items[16];
    size_t    cnt = 0U;
    int       rc;

    rc = dp_tlv_decode(p, len, rd91_dp_table, rd91_dp_table_n,
                       0, items, 16U, &cnt);
    if (rc != DP_OK || cnt == 0U || !rd91_dp_apply(items, cnt)) {
        apr_send(seq, 0x85U, NULL, 0U);   /* 整条拒绝 */
        return;
    }
    apr_send(seq, 0x85U, p, len);         /* 原样回显 */
    hub_business_dp_write(items, cnt);    /* arm_cmd/fog_cmd/mute -> 执行器 */
    apr_proto_send_report();              /* 写入后主动上报当前状态 */
}

static void apr_handle_request(uint8_t seq, uint8_t cmd,
                               const uint8_t *p, uint8_t len)
{
#if !RD91_APR_DEBUG
    if (!s_authed && cmd != 0x00U && cmd != 0x02U && cmd != 0x03U) {
        printf("[apr] cmd 0x%02X before cmd3, drop\r\n", cmd);
        return;
    }
#endif

    switch (cmd) {
    case 0x00U: apr_handle_cmd0(seq, p, len); break;
    case 0x02U: apr_handle_cmd2(seq, p, len); break;
    case 0x03U: apr_handle_cmd3(seq, p, len); break;
    case 0x04U: apr_handle_cmd4(seq, p, len); break;
    case 0x05U: apr_handle_cmd5(seq, p, len); break;
    case 0x06U:
        printf("[apr] cmd6 from peer (ignore)\r\n");
        break;
    default:
        printf("[apr] cmd 0x%02X not implemented\r\n", cmd);
        break;
    }
}

void apr_proto_init(void)
{
    proto_a6_rx_init(&s_rx);
    s_provisioned = true;    /* 调试：广播 state=0x02 */
    s_authed = true;         /* 调试：不强制 cmd3 */
    s_report_seq = 0x80U;
    s_rx_frames = 0U;
    s_bad_frames = 0U;
    rd91_dp_init();
}

void apr_proto_rx(const uint8_t *data, uint16_t len)
{
    const uint8_t *a5 = NULL;
    uint16_t       a5_len = 0U;
    bool           err = false;

    if (proto_a6_rx_feed(&s_rx, data, len, tick_ms(),
                         &a5, &a5_len, &err)) {
        uint8_t        seq = 0U;
        uint8_t        cmd = 0U;
        const uint8_t *payload = NULL;
        uint8_t        payload_len = 0U;

        if (!proto_a5_decode(a5, a5_len, &seq, &cmd,
                             &payload, &payload_len)) {
            s_bad_frames++;
            printf("[apr] bad A5\r\n");
            return;
        }

        s_rx_frames++;
        printf("[apr] rx seq=%u cmd=0x%02X len=%u\r\n",
               (unsigned)seq, cmd, (unsigned)payload_len);

        if ((cmd & 0x80U) != 0U) {
            return;   /* 对端应答/上报 */
        }
        apr_handle_request(seq, cmd, payload, payload_len);
    } else if (err) {
        s_bad_frames++;
        printf("[apr] bad A6/CRC\r\n");
    }
}

const char *apr_proto_state_str(void)
{
    return s_provisioned ? "provisioned" : "unprovisioned";
}

bool apr_proto_authed(void)
{
    return s_authed;
}

uint32_t apr_proto_rx_frames(void)
{
    return s_rx_frames;
}

uint32_t apr_proto_bad_frames(void)
{
    return s_bad_frames;
}

void apr_print_cmd0(void)
{
    uint8_t p[24] =
    {
        0x78, 0x56, 0x34, 0x12,                 /* nonce */
        0x40, 0x4D, 0xF8, 0x6A,                 /* unix */
        '+', '0', '8', ':', '0', '0',           /* +08:00 */
        'A', 'P', 'R', '-', 'd', 'e', 'b', 'u', 'g', '0'
    };
    apr_print_frame(0x00U, 0x00U, p, sizeof(p));
}

void apr_print_cmd2(void)
{
    apr_print_frame(0x02U, 0x02U, k_secret, 16U);
}

void apr_print_cmd3(void)
{
    apr_print_frame(0x01U, 0x03U, k_secret, 16U);
}

void apr_print_read(void)
{
    uint8_t p[1] = { 0x00U };   /* dp_cnt=0 -> 读全部 */
    apr_print_frame(0x03U, 0x04U, p, 1U);
}

void apr_print_write_arm(bool on)
{
    uint8_t p[3] = { 0x20U, 0x02U, on ? 1U : 0U };
    apr_print_frame(0x04U, 0x05U, p, 3U);
}

void apr_print_write_alarm(uint8_t value)
{
    uint8_t p[3] = { 0x29U, 0x02U, value };
    apr_print_frame(0x05U, 0x05U, p, 3U);
}
