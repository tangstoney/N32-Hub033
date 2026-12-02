/**
 * @file    hub_app.h
 * @brief   APR 主服务：0xFFF0 / FFF1(notify) / FFF2(write)
 *
 * 底层复用 SDK 的 16-bit RDTSS（raw data transfer server），
 * 这里只负责：
 *   - 把服务/特征 UUID 改成 APR 值
 *   - 收到 FFF2 写入 -> apr_proto_rx()
 *   - 把 notify 使能状态记下来
 */
#ifndef __HUB_APP_H__
#define __HUB_APP_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

#define HUB_SVC_UUID          0xFFF0U
#define HUB_CHAR_NOTIFY_UUID  0xFFF1U
#define HUB_CHAR_WRITE_UUID   0xFFF2U

enum
{
    HUB_IDX_SVC,
    HUB_IDX_WRITE_CHAR,
    HUB_IDX_WRITE_VAL,
    HUB_IDX_NTF_CHAR,
    HUB_IDX_NTF_VAL,
    HUB_IDX_NTF_CFG,
    HUB_IDX_NB,
};

/* 由 ns_ble_add_prf_func_register() 在协议栈就绪后调用 */
void hub_app_add(void);

/* 注册 profile task 和 itf（hub_app_add 内部调用） */
void hub_app_init(void);

/* 向手机发 FFE1 notify；未连接/未使能时直接丢弃 */
void hub_app_notify(const uint8_t *data, uint16_t length);

bool hub_app_notify_enabled(void);
/* 断开连接时清 CCCD 状态（下次连接要重新使能） */
void hub_app_clear_notify(void);

#ifdef __cplusplus
}
#endif
#endif /* __HUB_APP_H__ */
