/**
 * @file    console_hub.h
 * @brief   Hub WB033 命令行（USART1 PB6/PB7，115200）
 */
#ifndef __CONSOLE_HUB_H__
#define __CONSOLE_HUB_H__

#ifdef __cplusplus
extern "C" {
#endif

void console_hub_init(void);
void console_hub_poll(void);
void console_hub_help(void);

#ifdef __cplusplus
}
#endif
#endif /* __CONSOLE_HUB_H__ */
