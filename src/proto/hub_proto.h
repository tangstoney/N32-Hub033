/**
 * @file    hub_proto.h
 * @brief   Hub 侧私有协议命令层（A6/A5 收发 + HELLO/ARM/STATUS/EVENT）
 *
 * 传输绑定在 BLE 0xFFE0 上：FFE2 写入 -> hub_proto_rx()，
 * 应答 -> hub_app_notify()（FFE1）。片间 UART 后续复用同一套命令层。
 */
#ifndef __HUB_PROTO_H__
#define __HUB_PROTO_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

typedef enum
{
    HUB_EVT_PANIC  = 0x01,
    HUB_EVT_SMOKE  = 0x02,
    HUB_EVT_SHOCK  = 0x03,
    HUB_EVT_TAMPER = 0x04,
} hub_evt_t;

void hub_proto_init(void);

/* 设备主动上报 EVENT（cmd=0x30，seq 0x80~0xFF 自增） */
void hub_proto_send_event(uint8_t event_type, const uint8_t *tlv, uint8_t tlv_len);

/* 喂一个 FFE2 写入包（A6） */
void hub_proto_rx(const uint8_t *data, uint16_t len);

bool     hub_proto_armed(void);
uint32_t hub_proto_rx_frames(void);
uint32_t hub_proto_bad_frames(void);

/* 生成一条 HELLO 请求的 A6 十六进制样本，供 nRF Connect 手动写入。
 * 返回总字节数，0 表示失败。 */
uint16_t hub_proto_build_hello_sample(uint8_t *out, uint16_t max);

#ifdef __cplusplus
}
#endif
#endif /* __HUB_PROTO_H__ */
