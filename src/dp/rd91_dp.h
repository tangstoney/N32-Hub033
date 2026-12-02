/**
 * @file    rd91_dp.h
 * @brief   rd91 Hub 产品线 DP 点表（草拟，按 Link-rules《DP业务点表》规则）
 *
 * dpid 分配沿用旧私有 TLV 的点位：
 *   R  0x01~0x13：batt/fw/arm/vehicle/alarm/fog/charge/link/alert/rssi/uptime
 *                 + fob/smoke 聚合（fob_batt/smoke_batt/fob_alert/smoke_alert/
 *                   distance_m/near_unauth_cnt/auth_mode/fob_btn）
 *   RW 0x20~0x26：arm_cmd/alarm_mute/shock/voice/radar/report_interval/fog_cmd
 *   R  0x27~0x28：fob_fw/smoke_fw
 *
 * 产品线 PID 暂定 rd91hb（6 位小写，待云端分配）；调试固件用 debug0。
 */
#ifndef __RD91_DP_H__
#define __RD91_DP_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "dp_codec.h"

#define RD91_DP_PID             "rd91hb"
#define RD91_DP_PID_DEBUG       "debug0"

extern const dp_desc_t rd91_dp_table[];
extern const size_t    rd91_dp_table_n;

void   rd91_dp_init(void);

/* 取单个点；dpid 未定义/当前无值返回 false */
bool   rd91_dp_get_one(uint8_t dpid, dp_item_t *item);
/* 取所有「读全部 = Y」的点，返回点数 */
size_t rd91_dp_get_all(dp_item_t *items, size_t cap);
/* 按 dpid 列表取点，未知点跳过，返回点数 */
size_t rd91_dp_get_named(const uint8_t *dpids, size_t cnt,
                         dp_item_t *items, size_t cap);

/* 应用 cmd5 写入；任一项非法返回 false（调用方整条拒绝） */
bool   rd91_dp_apply(const dp_item_t *items, size_t cnt);

/* 状态给 BLE/G452 层用 */
bool   rd91_dp_arm(void);
bool   rd91_dp_set_arm(bool on);
void   rd91_dp_set_alarm(uint8_t alarm_state, uint8_t alert_bitmap);
void   rd91_dp_set_alarm_state(uint8_t alarm_state);   /* 保留 alert 位 */
void   rd91_dp_set_mute(bool on);
void   rd91_dp_set_link(uint8_t bitmap);
void   rd91_dp_set_rssi(int8_t rssi);
uint8_t rd91_dp_link(void);
int8_t  rd91_dp_rssi(void);
uint8_t rd91_dp_distance_m(void);   /* 理想环境估算，0 = 无 RSSI */
uint8_t rd91_dp_near_cnt(void);
bool    rd91_dp_set_near_cnt(uint8_t count);   /* 返回是否变化 */

/* Fob/Smoke 聚合与授权模式 */
bool    rd91_dp_set_auth(bool on);             /* 返回是否变化 */
bool    rd91_dp_auth(void);
bool    rd91_dp_set_fob_btn(uint8_t code);
uint8_t rd91_dp_fob_btn(void);
bool    rd91_dp_set_fog_cmd(bool on);
bool    rd91_dp_fog_cmd(void);
void    rd91_dp_set_fog_state(uint8_t state);
void    rd91_dp_set_fog_fault(bool on);     /* Smoke 放烟 5s 无应答 */
bool    rd91_dp_fog_fault(void);
void    rd91_dp_set_fob_batt(uint8_t level);
void    rd91_dp_set_smoke_batt(uint8_t level);
void    rd91_dp_set_fob_alert(uint8_t bits);
void    rd91_dp_set_smoke_alert(uint8_t bits);
void    rd91_dp_set_fob_fw(const uint8_t *ver);    /* 3 字节 */
void    rd91_dp_set_smoke_fw(const uint8_t *ver);

/* 台架：按 DP 名改值（G452 未到前模拟）；支持 "arm" 别名 */
bool   rd91_dp_debug_set(const char *name, int32_t value);
void   rd91_dp_dump(void);

#ifdef __cplusplus
}
#endif
#endif /* __RD91_DP_H__ */
