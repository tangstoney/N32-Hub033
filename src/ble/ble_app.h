/**
 * @file    ble_app.h
 * @brief   BLE 协议栈初始化 + 广播 N32-Hub
 */
#ifndef __BLE_APP_H__
#define __BLE_APP_H__

#ifdef __cplusplus
extern "C" {
#endif

void ble_app_init(void);

/* 调试：广播模式 / 连接数 */
int ble_app_adv_mode(void);
int ble_app_slave_num(void);
int ble_app_master_num(void);
int ble_app_mtu(void);
int ble_app_link_state(void);    /* 0 idle / 1 wait / 2 connecting / 3 connected */
int ble_app_link_target(void);   /* 0 none / 1 Fob / 2 Smoke */
/* 配对用：主动断开当前 Fob 链路（不影响手机/Smoke） */
void ble_app_disconnect_fob(void);
void ble_app_poll(void);

#ifdef __cplusplus
}
#endif
#endif /* __BLE_APP_H__ */
