/**
 * @file    app_user_config.h
 * @brief   BLE 应用配置（APR 规范 v1.0，调试 PID debug0）
 *
 * 广播名 APR-debug0-e9c25a；GATT 0xFFF0/FFF1/FFF2。
 * 调试身份见《通用协议框架》2.3；正式 PID/tail6 后续替换。
 */
#ifndef __APP_USER_CONFIG_H__
#define __APP_USER_CONFIG_H__

#ifdef __cplusplus
extern "C" {
#endif

#include "ns_adv_data_def.h"

/* Device name: APR-<product_id>-<tail6>，tail6 = device_id 尾 3 字节 hex。
 * 调试身份 e5d2...c25a -> APR-debug0-e9c25a。名称保持 17 字符。 */
#define CUSTOM_DEVICE_NAME                  "APR-debug0-e9c25a"

/* adv config */
#define CUSTOM_ADV_FAST_INTERVAL            160
#define CUSTOM_ADV_SLOW_INTERVAL            3200
#define CUSTOM_ADV_FAST_DURATION            30
#define CUSTOM_ADV_SLOW_DURATION            0

/* adv data: service UUID 0xFFF0 + complete name + 0xFFF4 state
 * flags(3 字节) 由 ns_adv 加；本串 28 字节，合计 31。 */
#define CUSTOM_USER_ADVERTISE_DATA \
            "\x03\x03\xF0\xFF" \
            "\x12\x09" CUSTOM_DEVICE_NAME \
            "\x04\x16\xF4\xFF\x02"
#define CUSTOM_USER_ADVERTISE_DATA_LEN      (sizeof(CUSTOM_USER_ADVERTISE_DATA)-1)

/* scan response: 0xFFF3 Service Data：protocol 0x10 / fw 0.2 / platform B=0x01 / 23 个 0 */
#define CUSTOM_USER_ADV_SCNRSP_DATA \
            "\x07\x16\xF3\xFF\x10\x00\x02\x01" \
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00" \
            "\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00\x00"
#define CUSTOM_USER_ADV_SCNRSP_DATA_LEN     (sizeof(CUSTOM_USER_ADV_SCNRSP_DATA)-1)

/* connection config */
#define MIN_CONN_INTERVAL                   10
#define MAX_CONN_INTERVAL                   60
#define SLAVE_LATENCY                       0
#define CONN_SUP_TIMEOUT                    5000
#define FIRST_CONN_PARAMS_UPDATE_DELAY      2000

/* 原型不配对、不加密（私有协议 v0.1） */
/* #define CFG_APP_SEC */

/* profiles: SDK 16-bit raw-data server/client, UUID 在 hub_app.c 里改成 0xFFF0/F1/F2 */
#define CFG_PRF_RDTSS_16BIT                 1
#define CFG_PRF_RDTSC_16BIT                 0
#define CFG_PRF_RDTSC                       0
#define CFG_PRF_RDTSS                       0

/* 业务容量：1 Smoke + 3 Fob + 2 手机 = 6 条（APP_CON_IDX_MAX） */
#define BLE_MASTER_CONN                     4
#define BLE_SLAVE_CONN                      2
#if (BLE_MASTER_CONN + BLE_SLAVE_CONN > 6)
#error BLE_MASTER_CONN + BLE_SLAVE_CONN exceed APP_CON_IDX_MAX
#endif

/* scan config（M3 连 Fob/Smoke 时用） */
#define SCAN_PARAM_TYPE                     GAPM_SCAN_TYPE_OBSERVER
#define SCAN_PARAM_PROP_ACTIVE              1
#define SCAN_PARAM_DUP_FILT_POL             GAPM_DUP_FILT_DIS
#define SCAN_PARAM_INTV                     160
#define SCAN_PARAM_WD                       150
#define SCAN_PARAM_DURATION                 0
#define SCAN_PARAM_CONNECT_EN               true

/* 栈内日志全部关闭，避免与 USART1 控制台争用 */
#define NS_LOG_ERROR_ENABLE                 0
#define NS_LOG_WARNING_ENABLE               0
#define NS_LOG_INFO_ENABLE                  0
#define NS_LOG_DEBUG_ENABLE                 0
#define NS_LOG_LPUART_ENABLE                0
#define NS_TIMER_ENABLE                     1

#define FIRMWARE_VERSION                    "0.2.0"
#define HARDWARE_VERSION                    "1.0.0"

#ifdef __cplusplus
}
#endif
#endif /* __APP_USER_CONFIG_H__ */
