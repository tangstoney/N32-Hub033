/**
 * @file    fob_central.h
 * @brief   Hub 作为 central 同时连接 Fob + Smoke，跑 APR 会话
 *
 * 不用 SDK 的 RDTSC 16-bit 客户端（它只有一个 conidx 实例），
 * 直接发 GATTC 命令做服务发现/订阅/写入，自己维护 2 路会话。
 */
#ifndef __FOB_CENTRAL_H__
#define __FOB_CENTRAL_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define FOB_KIND_NONE   0U
#define FOB_KIND_FOB    1U
#define FOB_KIND_SMOKE  2U

/* 多路 central 会话上限：1 路 Smoke + 最多 5 路 Fob（覆盖 master=6 的测试） */
#define FOB_SESSION_MAX 6U

/* 注册 GATTC 消息分发（ble_app_init 里调用） */
void fob_central_register(void);

/* 主循环调用：APR 握手超时兜底（cmd0 无应答也继续 cmd3/cmd4） */
void fob_central_poll(void);

/* master 连接建立/断开 */
void fob_central_link_added(uint8_t conidx, uint8_t kind);
void fob_central_link_removed(uint8_t conidx);

/* 某类设备的 APR 会话是否已就绪 */
bool fob_central_ready(uint8_t kind);

/* 当前就绪的链路数（调试用） */
uint8_t fob_central_ready_count(void);

/* 控制台：打印两路会话状态 */
void fob_central_dump(void);

/* 下行命令：arm_cmd 下发 Fob+Smoke；fog_cmd 只下发 Smoke */
void fob_central_send_arm(bool on);
void fob_central_send_fog(bool on);

#ifdef __cplusplus
}
#endif
#endif /* __FOB_CENTRAL_H__ */
