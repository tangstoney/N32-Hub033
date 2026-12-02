# Hub WB033 引脚与硬件接口（IMB-WB033-CAR01-V1）

> 依据：`原理图/IMB-WB033-CAR01-V1-SCH-20261128.pdf` 第 6 页 `10.MCU-WB033`。
> 固件默认 `BOARD=hub`；STB 评估板旧映射用 `BOARD=stb` 保留。

## 1. WB033 在 Hub 板上的职责

Hub 板是 **WB033 + G452** 双 MCU。WB033 只做：

- BLE 协议栈、广播、对手机/Fob/Smoke 的链路；
- 与 G452 的片间 USART2；
- 各路外设电源使能；
- 报警灯；
- G452 的 BOOT0/NRST 控制；
- 复位/蓝牙配对按键输入。

雷达、语音、段码屏、IMU、充电、库伦计都在 **G452 侧**，WB033 不直接驱动。

## 2. WB033 引脚表

| 功能 | 网络 | WB033 引脚 | 方向 | 说明 |
|---|---|---|---|---|
| G452 BOOT0 | G452-BOOT0 | **PA2** | 输出 | 低=正常启动 |
| G452 NRST | G452-NRST | **PA3** | 输出 | 低=复位，高=运行 |
| 复位按键 | RESET | **PB0** | 输入 | 外部 4.7k 上拉，按下低 |
| 蓝牙配对按键 | BT_CONNECT | **PB10** | 输入 | 外部 4.7k 上拉，按下低 |
| 报警红灯 | ALM_RED_CTRL | **PA6** | 输出 | J7 灯板，默认高亮 |
| 报警蓝灯 | ALM_BLUE_CTRL | **PC11** | 输出 | J7 灯板，默认高亮 |
| 24G 雷达电源 | 24G_PWREN | **PB1** | 输出 | LPW5210 EN，高开 |
| 功放电源 | PA_PWREN | **PB2** | 输出 | LPW5210 EN，高开 |
| 语音编解码电源 | CODE_PWREN | **PB3** | 输出 | LPW5210 EN，高开 |
| 段码屏电源 | LCD_PWREN | **PB11** | 输出 | LPW5210 EN，高开 |
| 报警灯板电源 | LED_PWREN | **PB12** | 输出 | LPW5210 EN，高开 |
| IMU 电源 | IMU_PWREN | **PB13** | 输出 | LPW5210 EN，高开 |
| 片间 UART TX | MCU_PB4_USART2_RXD | **PB4** | AF3 | 接 G452 RX |
| 片间 UART RX | MCU_PB5_USART2_TXD | **PB5** | AF3 | 接 G452 TX |
| 调试 UART TX/RX | LOG_USART1 | **PB6/PB7** | AF | 115200，`log.c` 固定 |
| SWD | PA4_SWDCLK/PA5_SWDIO | **PA4/PA5** | — | 不要占用 |
| 32.768kHz | PB8/PB9 | **PB8/PB9** | — | 晶振，不要配 GPIO |

PA0/PA1 在 Hub 原理图上未接外设，保持默认。

## 3. 电源使能

六路都是 **LPW5210B5F** 负载开关，EN 外部 4.7k 下拉，**高电平开**：

| rail | 电源 | 负载 |
|---|---|---|
| `24g` | VCC_5V_24G | 24G 雷达 |
| `pa` | VCC_5V0_PA | 音频功放 |
| `code` | VCC_3V3_CODE | WT2003 语音 |
| `imu` | VCC_3V3_IMU | 两颗 QMI8A01z |
| `lcd` | VCC_3V3_LCD | 段码屏 |
| `led` | VCC_3V3_LED | 报警灯板 |

固件启动时默认全部打开，再释放 G452 复位。控制台可单独开关：

```text
pwr
pwr 24g on
pwr all off
```

## 4. 按键 / 报警灯

- `RESET`（PB0）：恢复出厂设置按键，低有效；当前固件按下后给 G452 一个复位脉冲。
- `BT_CONNECT`（PB10）：蓝牙配对按键，低有效；当前固件向 G452 发 `PAIR\n`。
- `ALM_RED_CTRL`/`ALM_BLUE_CTRL`：J7 灯板接口，默认高电平亮；若实测相反改
  `board_hub.h` 的 `BOARD_ALM_ON_LEVEL`。

## 5. G452 控制

```text
g452                 # 查看 BOOT0/NRST
g452 boot0 1         # BOOT0 拉高（进 Bootloader）
g452 hold 1          # 保持 G452 复位
g452 reset           # 20ms 复位脉冲
```

## 6. 库伦计 CW2217（在 G452 侧）

原理图第 11 页 `15.Power CW2217_BMS`：

- CW2217 挂在 **G452 的 I2C1**：`PWR_PB6-I2C1_SCL` / `PWR_PB7-I2C1_SDA`；
- INT_N 接 G452，采样电阻 **10mΩ**；
- 7-bit 地址 **0x64**，VERSION(0x00)=0xA0。

**WB033 没有这根 I2C**：它的 PB6/PB7 是调试 USART1。因此 Hub 版固件不实例化电量计；
驱动已放在 `src/drivers/cw2217.c`，G452 固件初始化 I2C1(PB6/PB7) 后：

```c
if (cw2217_init(I2C1)) {
    cw2217_data_t d;
    cw2217_read_all(&d);
    /* d.voltage_mv / d.current_ma / d.soc_centi / d.temp_deci_c */
}
```

### 台架验证（评估板）

评估板可以把 CW2217 飞线到 I2C1 **PA1(SCL)/PA0(SDA)**，编译时打开：

```bash
make BOARD=hub RD91_GAUGE_BENCH_WB033=1 -j8
```

控制台 `gauge` 会读 VERSION/电压/电流/SOC/温度/循环次数。真实 Hub 板保持默认 0。

## 7. 构建

```bash
make -j8                                      # 真实 Hub 板（默认）
make BOARD=stb -j8                            # STB 评估板旧固件
make BOARD=hub RD91_GAUGE_BENCH_WB033=1 -j8   # 台架 CW2217
make release=y -j8                            # -Os
```

产物：`build/rd91_hub033.elf/.hex/.bin/.map`。

## 8. 控制台命令

```text
help / ver / log on|off
pwr [rail|all] [on|off]
g452 [boot0 0|1] [hold 0|1] [reset]
alm [red|blue|both] [on|off]
btn
link / link read / link stat
gauge            # 仅台架编译时真正读 CW2217
```
