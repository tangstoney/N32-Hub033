/**
 * @file    logctl.c
 * @brief   异步日志开关
 */
#include <stdio.h>
#include "logctl.h"

static bool s_on = false;

void logctl_init(void)
{
    s_on = false;      /* 默认定时日志关闭；需要时 log on */
}

void logctl_set(bool on)
{
    s_on = on;
    printf("log: async logs %s\r\n", on ? "on" : "off");
}

bool logctl_enabled(void)
{
    return s_on;
}
