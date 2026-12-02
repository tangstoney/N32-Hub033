/**
 * @file    apr_proto.h
 * @brief   公司近场协议 APR（Link-rules BLE 规范 v1.0）Hub 侧实现
 *
 * 链路：APR-<pid>-<tail6> / GATT 0xFFF0/FFF1/FFF2 / A6 包内 A5 逻辑帧。
 * 命令：cmd0 身份、cmd2 配网、cmd3 校验、cmd4 读 DP、cmd5 写 DP、cmd6 上报。
 *
 * 调试模式（RD91_APR_DEBUG=1）：
 *   - 广播 state=0x02，设备视为已配网
 *   - cmd2/cmd3 接受调试万能 secret；cmd4/5/6 不强制先 cmd0/cmd3
 *   - 不主动断开坏帧，方便 nRF Connect 反复试
 */
#ifndef __APR_PROTO_H__
#define __APR_PROTO_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void apr_proto_init(void);
void apr_proto_rx(const uint8_t *data, uint16_t len);

/* 设备主动上报 cmd6/0x86 */
void apr_proto_send_report(void);
/* 只上报指定 DP（例如近场数量变化只发 0x09/0x11） */
void apr_proto_send_dps(const uint8_t *dpids, uint8_t cnt);
void apr_proto_send_event(uint8_t event_type);   /* 1 panic / 2 smoke / 3 shock / 4 tamper */

/* 控制台：打印要粘贴到 nRF Connect 的 A6 包（不发送） */
void apr_print_cmd0(void);
void apr_print_cmd2(void);
void apr_print_cmd3(void);
void apr_print_read(void);
void apr_print_write_arm(bool on);
void apr_print_write_alarm(uint8_t value);   /* 0x29: 1 手动报警 / 2 静音 */

const char *apr_proto_state_str(void);
bool        apr_proto_authed(void);
uint32_t    apr_proto_rx_frames(void);
uint32_t    apr_proto_bad_frames(void);

#ifdef __cplusplus
}
#endif
#endif /* __APR_PROTO_H__ */
