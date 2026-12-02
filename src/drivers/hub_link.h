/**
 * @file    hub_link.h
 * @brief   WB033 <-> G452 片间 USART2（PB4 TX / PB5 RX，115200 8N1）
 *
 * 原理图 IMB-WB033-CAR01-V1 第 6 页：
 *   WB033 PB4 -> G452 PB5 (MCU_PB4_USART2_RXD/TXD 交叉)
 *   WB033 PB5 <- G452 PB4
 *
 * 当前只做透明字节收发，A5/A6 私有协议后续在这层之上加。
 */
#ifndef __HUB_LINK_H__
#define __HUB_LINK_H__

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stdbool.h>

void hub_link_init(void);

/* 主循环取接收字节；返回实际拷贝字节数 */
uint16_t hub_link_read(uint8_t *buf, uint16_t max);

/* 阻塞发送 */
void hub_link_send(const uint8_t *buf, uint16_t len);
void hub_link_send_str(const char *s);

uint32_t hub_link_rx_count(void);
uint32_t hub_link_overflow_count(void);

#ifdef __cplusplus
}
#endif
#endif /* __HUB_LINK_H__ */
