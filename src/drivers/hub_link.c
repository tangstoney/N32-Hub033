/**
 * @file    hub_link.c
 * @brief   WB033 <-> G452 片间 USART2 驱动（中断接收 + 环形缓冲）
 */
#include <string.h>
#include "hub_link.h"
#include "board_hub.h"
#include "n32wb033.h"
#include "n32wb033_gpio.h"
#include "n32wb033_rcc.h"
#include "n32wb033_usart.h"
#include "misc.h"

#define HUB_LINK_RX_BUF_SIZE 256U
#define HUB_LINK_RX_BUF_MASK (HUB_LINK_RX_BUF_SIZE - 1U)

static volatile uint8_t  s_rx_buf[HUB_LINK_RX_BUF_SIZE];
static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;
static volatile uint32_t s_rx_count;
static volatile uint32_t s_overflow_count;

void hub_link_init(void)
{
    GPIO_InitType  gpio;
    USART_InitType usart;
    NVIC_InitType  nvic;

    RCC_EnableAPB1PeriphClk(BOARD_LINK_CLK, ENABLE);
    RCC_EnableAPB2PeriphClk(BOARD_LINK_GPIO_CLK, ENABLE);

    GPIO_InitStruct(&gpio);
    gpio.GPIO_Mode      = GPIO_MODE_AF_PP;
    gpio.GPIO_Pull      = GPIO_PULL_UP;
    gpio.GPIO_Alternate = BOARD_LINK_AF;
    gpio.GPIO_Current   = GPIO_DS_2MA;

    gpio.Pin = BOARD_LINK_TX_PIN;
    GPIO_InitPeripheral(BOARD_LINK_PORT, &gpio);

    gpio.Pin = BOARD_LINK_RX_PIN;
    GPIO_InitPeripheral(BOARD_LINK_PORT, &gpio);

    USART_StructInit(&usart);
    usart.BaudRate     = 115200;
    usart.WordLength   = USART_WL_8B;
    usart.StopBits     = USART_STPB_1;
    usart.Parity       = USART_PE_NO;
    usart.Mode         = USART_MODE_RX | USART_MODE_TX;
    usart.OverSampling = USART_16OVER;
    USART_Init(BOARD_LINK_USART, &usart);

    USART_ConfigInt(BOARD_LINK_USART, USART_INT_RXDNE, ENABLE);

    nvic.NVIC_IRQChannel         = USART2_IRQn;
    nvic.NVIC_IRQChannelPriority = NVIC_PRIORITY_2;
    nvic.NVIC_IRQChannelCmd      = ENABLE;
    NVIC_Init(&nvic);

    USART_Enable(BOARD_LINK_USART, ENABLE);

    s_rx_head = 0U;
    s_rx_tail = 0U;
    s_rx_count = 0U;
    s_overflow_count = 0U;
}

uint16_t hub_link_read(uint8_t *buf, uint16_t max)
{
    uint16_t n = 0U;

    if (buf == NULL || max == 0U) {
        return 0U;
    }

    while (s_rx_tail != s_rx_head && n < max) {
        buf[n++] = s_rx_buf[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1U) & HUB_LINK_RX_BUF_MASK);
    }
    return n;
}

void hub_link_send(const uint8_t *buf, uint16_t len)
{
    uint16_t i;

    if (buf == NULL) {
        return;
    }

    for (i = 0U; i < len; i++) {
        while (USART_GetFlagStatus(BOARD_LINK_USART, USART_FLAG_TXDE) == RESET) {
        }
        USART_SendData(BOARD_LINK_USART, buf[i]);
    }
}

void hub_link_send_str(const char *s)
{
    if (s != NULL) {
        hub_link_send((const uint8_t *)s, (uint16_t)strlen(s));
    }
}

uint32_t hub_link_rx_count(void)
{
    return s_rx_count;
}

uint32_t hub_link_overflow_count(void)
{
    return s_overflow_count;
}

void USART2_IRQHandler(void)
{
    if (USART_GetIntStatus(BOARD_LINK_USART, USART_INT_RXDNE) != RESET) {
        uint8_t c = (uint8_t)USART_ReceiveData(BOARD_LINK_USART);
        uint16_t next = (uint16_t)((s_rx_head + 1U) & HUB_LINK_RX_BUF_MASK);

        if (next != s_rx_tail) {
            s_rx_buf[s_rx_head] = c;
            s_rx_head = next;
            s_rx_count++;
        } else {
            s_overflow_count++;
        }
        USART_ClrFlag(BOARD_LINK_USART, USART_FLAG_RXDNE);
    }
}
