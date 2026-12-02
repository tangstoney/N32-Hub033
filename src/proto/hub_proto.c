/**
 * @file    hub_proto.c
 * @brief   Hub 私有协议命令层
 *
 * 已实现（phone/Hub 链路）：
 *   HELLO 0x01 -> 0x81
 *   ARM 0x10 -> 0x90, DISARM 0x11 -> 0x91
 *   STATUS_REQ 0x20 -> 0xA0 (TLV: batt/fw/arm/link/uptime)
 *   EVENT 0x30 -> 0xB0
 *   HEARTBEAT 0x50 -> 0xD0
 *   TIME_SYNC 0x60 -> 0xE0
 *
 * 当前没有 G452，armed/status 是 Hub 本地占位；G452 到货后状态由它提供，
 * 命令通过片间 UART 转发。
 */
#include <stdio.h>
#include <string.h>

#include "hub_proto.h"
#include "proto_codec.h"
#include "hub_app.h"
#include "tick.h"

#define PROTO_VER          0x01U
#define PROTO_DEV_HUB      0x01U
#define PROTO_FW_MAJOR     0x00U
#define PROTO_FW_MINOR     0x02U
#define PROTO_FW_PATCH     0x00U
#define PROTO_CAP_BLE      0x0001U
#define PROTO_CAP_UART     0x0002U
#define PROTO_BATT_UNKNOWN 0xFFU

#define PROTO_FRAG_SIZE    17U     /* MTU 23 -> ATT 20 -> A6 data 17 */
#define PROTO_RSP_MAX      96U

static proto_a6_rx_t s_rx;
static bool          s_armed;
static uint32_t      s_unix;
static uint32_t      s_rx_frames;
static uint32_t      s_bad_frames;
static uint8_t       s_report_seq;

static void tlv_add(uint8_t *buf, uint16_t *n, uint8_t dpid,
                    const void *value, uint8_t value_len)
{
    buf[(*n)++] = dpid;
    buf[(*n)++] = (uint8_t)(value_len + 1U);   /* len = dpid + value */
    if (value_len > 0U) {
        memcpy(&buf[*n], value, value_len);
        *n += value_len;
    }
}

static void hub_proto_send(uint8_t seq, uint8_t cmd,
                           const uint8_t *payload, uint8_t payload_len)
{
    uint8_t  a5[PROTO_A5_MAX];
    uint16_t a5_len = 0U;
    uint16_t off = 0U;
    uint8_t  sn = 0U;
    uint8_t  pkt[PROTO_FRAG_SIZE + 3U];

    if (!proto_a5_encode(seq, cmd, payload, payload_len,
                         a5, sizeof(a5), &a5_len)) {
        return;
    }

    while (off < a5_len) {
        uint16_t chunk = (uint16_t)(a5_len - off);
        bool last;
        uint16_t pkt_len;

        if (chunk > PROTO_FRAG_SIZE) {
            chunk = PROTO_FRAG_SIZE;
        }
        last = ((uint16_t)(off + chunk) >= a5_len);

        pkt_len = proto_a6_wrap(&a5[off], chunk,
                                (uint8_t)(sn | (last ? 0x80U : 0x00U)),
                                pkt, sizeof(pkt));
        if (pkt_len == 0U) {
            break;
        }

        printf("[proto] tx pkt %u:", (unsigned)pkt_len);
        {
            uint16_t i;
            for (i = 0U; i < pkt_len; i++) {
                printf(" %02X", pkt[i]);
            }
            printf("\r\n");
        }

        hub_app_notify(pkt, pkt_len);

        off = (uint16_t)(off + chunk);
        sn++;
    }

    printf("[proto] tx cmd=0x%02X seq=%u len=%u\r\n",
           cmd, (unsigned)seq, (unsigned)a5_len);
}

static void hub_proto_status(uint8_t seq)
{
    uint8_t  buf[PROTO_RSP_MAX];
    uint16_t n = 0U;
    uint8_t  batt = PROTO_BATT_UNKNOWN;
    uint8_t  fw[3] = { PROTO_FW_MAJOR, PROTO_FW_MINOR, PROTO_FW_PATCH };
    uint8_t  arm = s_armed ? 1U : 0U;
    uint8_t  link = 0x01U;          /* bit0 手机；Fob/Smoke 后续补 */
    uint32_t uptime = tick_ms() / 1000U;

    tlv_add(buf, &n, 0x01, &batt, 1U);       /* batt */
    tlv_add(buf, &n, 0x02, fw, 3U);          /* fw_version */
    tlv_add(buf, &n, 0x03, &arm, 1U);        /* arm_state */
    tlv_add(buf, &n, 0x08, &link, 1U);       /* link_bitmap */
    tlv_add(buf, &n, 0x0B, &uptime, 4U);     /* uptime_s */

    hub_proto_send(seq, 0xA0U, buf, (uint8_t)n);
}

static void hub_proto_request(uint8_t seq, uint8_t cmd,
                              const uint8_t *payload, uint8_t payload_len)
{
    uint8_t rsp[PROTO_RSP_MAX];
    uint8_t rlen = 0U;
    uint8_t rcmd;

    (void)payload;
    (void)payload_len;

    switch (cmd) {
    case 0x01U:   /* HELLO */
        rsp[0] = PROTO_VER;
        rsp[1] = PROTO_DEV_HUB;
        rsp[2] = PROTO_FW_MAJOR;
        rsp[3] = PROTO_FW_MINOR;
        rsp[4] = PROTO_FW_PATCH;
        rsp[5] = (uint8_t)(PROTO_CAP_BLE | PROTO_CAP_UART);
        rsp[6] = 0x00U;
        rsp[7] = PROTO_BATT_UNKNOWN;
        rsp[8] = s_armed ? 1U : 0U;
        rlen = 9U;
        rcmd = 0x81U;
        break;

    case 0x10U:   /* ARM */
        s_armed = true;
        rsp[0] = 0x00U;
        rlen = 1U;
        rcmd = 0x90U;
        break;

    case 0x11U:   /* DISARM */
        s_armed = false;
        rsp[0] = 0x00U;
        rlen = 1U;
        rcmd = 0x91U;
        break;

    case 0x20U:   /* STATUS_REQ */
        hub_proto_status(seq);
        return;

    case 0x30U:   /* EVENT */
        rsp[0] = 0x00U;
        rlen = 1U;
        rcmd = 0xB0U;
        break;

    case 0x50U:   /* HEARTBEAT */
        rsp[0] = s_armed ? 1U : 0U;
        rlen = 1U;
        rcmd = 0xD0U;
        break;

    case 0x60U:   /* TIME_SYNC */
        if (payload_len >= 4U) {
            memcpy(&s_unix, payload, 4U);
        }
        rsp[0] = 0x00U;
        rlen = 1U;
        rcmd = 0xE0U;
        break;

    default:
        rsp[0] = 0xFFU;   /* 未知命令 */
        rlen = 1U;
        rcmd = (uint8_t)(cmd | 0x80U);
        break;
    }

    hub_proto_send(seq, rcmd, rsp, rlen);
}

void hub_proto_init(void)
{
    proto_a6_rx_init(&s_rx);
    s_armed = false;
    s_unix = 0U;
    s_rx_frames = 0U;
    s_bad_frames = 0U;
    s_report_seq = 0x80U;
}

void hub_proto_send_event(uint8_t event_type, const uint8_t *tlv, uint8_t tlv_len)
{
    uint8_t payload[32];
    uint8_t n = 0U;

    payload[n++] = event_type;
    if (tlv != NULL && tlv_len > 0U &&
        (uint16_t)(n + tlv_len) <= (uint16_t)sizeof(payload)) {
        memcpy(&payload[n], tlv, tlv_len);
        n = (uint8_t)(n + tlv_len);
    }

    hub_proto_send(s_report_seq, 0x30U, payload, n);

    s_report_seq++;
    if (s_report_seq < 0x80U) {
        s_report_seq = 0x80U;
    }
}

void hub_proto_rx(const uint8_t *data, uint16_t len)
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
            printf("[proto] bad A5\r\n");
            return;
        }

        s_rx_frames++;
        printf("[proto] rx seq=%u cmd=0x%02X len=%u\r\n",
               (unsigned)seq, cmd, (unsigned)payload_len);

        if ((cmd & 0x80U) != 0U) {
            /* 对端应答/上报，当前只记录 */
            return;
        }

        hub_proto_request(seq, cmd, payload, payload_len);
    } else if (err) {
        s_bad_frames++;
        printf("[proto] bad A6/CRC\r\n");
    }
}

bool hub_proto_armed(void)
{
    return s_armed;
}

uint32_t hub_proto_rx_frames(void)
{
    return s_rx_frames;
}

uint32_t hub_proto_bad_frames(void)
{
    return s_bad_frames;
}

uint16_t hub_proto_build_hello_sample(uint8_t *out, uint16_t max)
{
    /* phone HELLO: proto_ver=1, device_type=0(phone), fw=0.1.0 */
    const uint8_t payload[5] = { 0x01U, 0x00U, 0x00U, 0x01U, 0x00U };
    uint8_t  a5[PROTO_A5_MAX];
    uint16_t a5_len = 0U;

    if (out == NULL) {
        return 0U;
    }
    if (!proto_a5_encode(0x01U, 0x01U, payload, sizeof(payload),
                         a5, sizeof(a5), &a5_len)) {
        return 0U;
    }
    return proto_a6_wrap(a5, a5_len, 0x80U, out, max);
}
