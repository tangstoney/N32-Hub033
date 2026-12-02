/**
 * @file    proto_codec.h
 * @brief   rd91 近场私有协议编解码：A5 逻辑帧 / A6 BLE 包 / CRC8
 *
 * 依据：docs/近场链路-私有协议.md v0.1
 *   A5: A5 | seq | cmd | len | payload(len) | crc8
 *   A6: A6 | frag_sn | data(F) | crc8
 *   CRC8: poly 0x07, init 0, 不反射, 无最终异或
 *
 * 本文件不依赖任何 MCU SDK，可在 PC 上做 host 单测。
 */
#ifndef __PROTO_CODEC_H__
#define __PROTO_CODEC_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define PROTO_A5_HEADER        5U
#define PROTO_A5_MAX_PAYLOAD   240U
#define PROTO_A5_MAX           (PROTO_A5_HEADER + PROTO_A5_MAX_PAYLOAD)
#define PROTO_A6_MAX_DATA      512U
#define PROTO_A6_MAX_PACKET    (PROTO_A6_MAX_DATA + 3U)
#define PROTO_A6_TIMEOUT_MS    10000U

/* CRC8, poly 0x07, init 0 */
uint8_t proto_crc8(const uint8_t *data, uint16_t len);

/* 组 A5 帧。成功返回 true，*out_len 为总长度（len+5）。 */
bool proto_a5_encode(uint8_t seq, uint8_t cmd,
                     const uint8_t *payload, uint8_t payload_len,
                     uint8_t *out, uint16_t out_max, uint16_t *out_len);

/* 拆 A5 帧。payload 指向帧内数据，不外借生命周期。 */
bool proto_a5_decode(const uint8_t *frame, uint16_t frame_len,
                     uint8_t *seq, uint8_t *cmd,
                     const uint8_t **payload, uint8_t *payload_len);

/* 组一个 A6 包：A6 | frag_sn | data | crc8。返回包总长度。 */
uint16_t proto_a6_wrap(const uint8_t *data, uint16_t len, uint8_t frag_sn,
                       uint8_t *out, uint16_t out_max);

typedef struct
{
    uint8_t  buf[PROTO_A6_MAX_DATA];
    uint16_t len;
    uint32_t last_ms;
    bool     active;
} proto_a6_rx_t;

void proto_a6_rx_init(proto_a6_rx_t *rx);

/* 喂一个 GATT 写入包（A6）。
 * 返回 true 表示重组出一整条 A5 帧，*a5 / *a5_len 指向 rx->buf。
 * 返回 false 表示还没收齐或包非法；非法时 *err 置 true。 */
bool proto_a6_rx_feed(proto_a6_rx_t *rx, const uint8_t *pkt, uint16_t pkt_len,
                      uint32_t now_ms, const uint8_t **a5, uint16_t *a5_len,
                      bool *err);

#ifdef __cplusplus
}
#endif
#endif /* __PROTO_CODEC_H__ */
