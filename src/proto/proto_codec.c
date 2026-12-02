/**
 * @file    proto_codec.c
 * @brief   rd91 私有协议编解码实现（无 SDK 依赖）
 */
#include <string.h>
#include "proto_codec.h"

uint8_t proto_crc8(const uint8_t *data, uint16_t len)
{
    uint8_t crc = 0U;
    uint16_t i;
    uint8_t  b;

    if (data == NULL) {
        return 0U;
    }

    for (i = 0U; i < len; i++) {
        crc ^= data[i];
        for (b = 0U; b < 8U; b++) {
            if (crc & 0x80U) {
                crc = (uint8_t)((crc << 1) ^ 0x07U);
            } else {
                crc = (uint8_t)(crc << 1);
            }
        }
    }
    return crc;
}

bool proto_a5_encode(uint8_t seq, uint8_t cmd,
                     const uint8_t *payload, uint8_t payload_len,
                     uint8_t *out, uint16_t out_max, uint16_t *out_len)
{
    uint16_t total;

    if (out == NULL || out_len == NULL || payload_len > PROTO_A5_MAX_PAYLOAD) {
        return false;
    }
    if (payload_len > 0U && payload == NULL) {
        return false;
    }

    total = (uint16_t)(PROTO_A5_HEADER + payload_len);
    if (out_max < total) {
        return false;
    }

    out[0] = 0xA5U;
    out[1] = seq;
    out[2] = cmd;
    out[3] = payload_len;
    if (payload_len > 0U) {
        memcpy(&out[4], payload, payload_len);
    }
    out[4 + payload_len] = proto_crc8(out, (uint16_t)(4U + payload_len));

    *out_len = total;
    return true;
}

bool proto_a5_decode(const uint8_t *frame, uint16_t frame_len,
                     uint8_t *seq, uint8_t *cmd,
                     const uint8_t **payload, uint8_t *payload_len)
{
    uint8_t len;

    if (frame == NULL || frame_len < PROTO_A5_HEADER) {
        return false;
    }
    if (frame[0] != 0xA5U) {
        return false;
    }

    len = frame[3];
    if (len > PROTO_A5_MAX_PAYLOAD) {
        return false;
    }
    if (frame_len != (uint16_t)(PROTO_A5_HEADER + len)) {
        return false;
    }
    if (proto_crc8(frame, (uint16_t)(frame_len - 1U)) != frame[frame_len - 1U]) {
        return false;
    }

    if (seq != NULL) {
        *seq = frame[1];
    }
    if (cmd != NULL) {
        *cmd = frame[2];
    }
    if (payload != NULL) {
        *payload = &frame[4];
    }
    if (payload_len != NULL) {
        *payload_len = len;
    }
    return true;
}

uint16_t proto_a6_wrap(const uint8_t *data, uint16_t len, uint8_t frag_sn,
                       uint8_t *out, uint16_t out_max)
{
    uint16_t total;

    if (data == NULL || out == NULL) {
        return 0U;
    }

    total = (uint16_t)(len + 3U);   /* A6 + frag + data + crc */
    if (out_max < total) {
        return 0U;
    }

    out[0] = 0xA6U;
    out[1] = frag_sn;
    memcpy(&out[2], data, len);
    out[2 + len] = proto_crc8(out, (uint16_t)(2U + len));
    return total;
}

void proto_a6_rx_init(proto_a6_rx_t *rx)
{
    if (rx == NULL) {
        return;
    }
    rx->len = 0U;
    rx->last_ms = 0U;
    rx->active = false;
}

bool proto_a6_rx_feed(proto_a6_rx_t *rx, const uint8_t *pkt, uint16_t pkt_len,
                      uint32_t now_ms, const uint8_t **a5, uint16_t *a5_len,
                      bool *err)
{
    uint8_t  frag_sn;
    uint16_t data_len;

    if (err != NULL) {
        *err = false;
    }
    if (rx == NULL || pkt == NULL || a5 == NULL || a5_len == NULL) {
        if (err != NULL) {
            *err = true;
        }
        return false;
    }

    /* 10 秒收不齐，清空重来 */
    if (rx->active && (uint32_t)(now_ms - rx->last_ms) > PROTO_A6_TIMEOUT_MS) {
        rx->len = 0U;
        rx->active = false;
    }

    if (pkt_len < 4U || pkt[0] != 0xA6U) {
        if (err != NULL) {
            *err = true;
        }
        rx->len = 0U;
        rx->active = false;
        return false;
    }
    if (proto_crc8(pkt, (uint16_t)(pkt_len - 1U)) != pkt[pkt_len - 1U]) {
        if (err != NULL) {
            *err = true;
        }
        rx->len = 0U;
        rx->active = false;
        return false;
    }

    frag_sn = pkt[1];
    data_len = (uint16_t)(pkt_len - 3U);

    if ((frag_sn & 0x7FU) == 0U) {
        rx->len = 0U;
        rx->active = true;
    } else if (!rx->active) {
        /* 不是首片且没有重组上下文，丢弃 */
        if (err != NULL) {
            *err = true;
        }
        return false;
    }

    if ((uint32_t)rx->len + data_len > PROTO_A6_MAX_DATA) {
        if (err != NULL) {
            *err = true;
        }
        rx->len = 0U;
        rx->active = false;
        return false;
    }

    memcpy(&rx->buf[rx->len], &pkt[2], data_len);
    rx->len = (uint16_t)(rx->len + data_len);
    rx->last_ms = now_ms;

    if ((frag_sn & 0x80U) != 0U) {
        *a5 = rx->buf;
        *a5_len = rx->len;
        rx->len = 0U;
        rx->active = false;
        return true;
    }
    return false;
}
