/**
 * @file    hub_business.h
 * @brief   Hub 业务：Fob 按键 / 授权模式 / 报警 / 放烟 / 手机写 DP
 *
 * 只做业务决策，输出到两个方向：
 *   - 手机：更新 rd91_dp，由 apr_proto 的 cmd6 主动上报
 *   - 执行器：STB 评估板走 alarm/voice；真实 Hub 走 G452 片间串口
 *
 * Fob/Smoke 的 BLE central 接上后，再由这里下发 arm_cmd/fog_cmd。
 */
#ifndef __HUB_BUSINESS_H__
#define __HUB_BUSINESS_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "dp_codec.h"

void hub_business_init(void);

/* 链路状态（手机 / Fob / Smoke），auth_mode = 手机 || Fob */
void hub_business_link(bool phone, bool fob, bool smoke);

/* Fob 按键 1..5：1 布防 / 2 撤防 / 3 报警 / 4 静音 / 5 配对 */
void hub_business_fob_btn(uint8_t code);

/* 手动置授权模式（调试） */
void hub_business_auth(bool on);

/* 放烟命令（手机/手动触发；central 接上后转发 Smoke） */
void hub_business_fog(bool on);

/* IMU 砸车（自动源，受 auth_mode 抑制） */
void hub_business_impact(bool on);

/* 手机手动事件：1 panic / 2 smoke / 3 shock / 4 tamper，bypass auth */
void hub_business_event(uint8_t event_type);

/* 手机 cmd5 写 DP 后的执行器同步（arm_cmd / fog_cmd / alarm_mute / alarm_cmd） */
void hub_business_dp_write(const dp_item_t *items, size_t cnt);

/* 主循环调用：放烟 5s 无 Smoke 应答 -> fog_fault */
void hub_business_poll(void);

/* Smoke 上报 fog_state 时清除故障/等待 */
void hub_business_smoke_fog_state(uint8_t state);

/* 蓝牙配对窗口（demo：日志 + 通知 G452） */
void hub_business_pair(void);

#ifdef __cplusplus
}
#endif
#endif /* __HUB_BUSINESS_H__ */
