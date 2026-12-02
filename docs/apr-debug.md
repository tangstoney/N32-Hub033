# APR BLE 调试（rd91 Hub / debug0）

> 规范：`Link-rules/BLE协议规范.md` v1.0、`通用协议框架.md` 2.3 调试万能身份。
> 旧自造 `N32-Hub` / `0xFFE0` / `0x01~0x70` 协议已废弃。

## 1. 链路

| 项 | 值 |
|---|---|
| 广播名 | `APR-debug0-e9c25a` |
| 主服务 | `0xFFF0` |
| 通知 | `0xFFF1` Notify |
| 写 | `0xFFF2` Write / Write Without Response |
| 传输 | 每个 BLE 包都是 A6；里面是 A5 逻辑帧；CRC8 poly 0x07 |
| 广播 | `0xFFF4` Service Data：state=0x02 / power=battery |
| 扫描响应 | `0xFFF3` Service Data：protocol 0x10 / fw 0.2 / platform B=0x01 |

调试固件 `RD91_APR_DEBUG=1`：

- 广播 state 直接是 `0x02`；
- cmd2/cmd3 接受调试 secret；
- **cmd4/cmd5/cmd6 不强制先 cmd0/cmd3**，连上就能读/写；
- 坏帧只打印、不主动断开；
- 身份固定用调试万能值（见下）。

正式固件把 `RD91_APR_DEBUG` 设为 0，就恢复规范的 `cmd0 → cmd3 → cmd4/5/6` 顺序。

## 2. 手机连接（nRF Connect）

1. 扫描并连接 **`APR-debug0-e9c25a`**（旧 `N32-Hub` 不会再广播）；
2. 展开服务 **`0xFFF0`**；
3. 打开 **`0xFFF1`** 的 Notify；
4. 串口输入 `apr read`，把打印的 A6 包写到 **`0xFFF2`**；
5. 手机 FFF1 会收到 `cmd=0x84` 的 DP TLV；串口同时打印 `[apr] rx/tx`。

不需要先发 cmd0/cmd3；调试固件直接接受业务命令。

## 3. 串口命令

```text
apr                          # 状态：state/auth/arm/link/rx/bad
apr cmd0                     # 打印 cmd0 的 A6 包（身份握手）
apr cmd2                     # 打印 cmd2 的 A6 包（写调试 secret）
apr cmd3                     # 打印 cmd3 的 A6 包（凭证校验）
apr read                     # 打印 cmd4 读全部 DP 的 A6 包
apr write arm 0|1            # 打印 cmd5 写 arm_cmd 的 A6 包
apr report                   # 设备主动 cmd6 上报当前 DP
apr evt panic|smoke|shock|tamper  # 设备主动 cmd6 告警上报
```

`apr xxx` 只打印、不发送；把 `[apr] pkt` 行里的十六进制按顺序写到 FFF2。

## 4. 常用帧（当前固件实际打印）

```text
apr read（读全部 DP，单包）:
A6 80 A5 03 04 01 00 9A 31

apr cmd0（身份握手，两包，按顺序写）:
A6 00 A5 00 00 18 78 56 34 12 40 4D F8 6A 2B 30 38 3A 30 27
A6 81 30 41 50 52 2D 64 65 62 75 67 30 B5 F5

apr cmd3（调试 secret，两包）:
A6 00 A5 01 03 10 3B 7E 1D 9A 5C 04 F2 8E 6D 8B 0A 47 C2 A7
A6 81 F9 E5 13 31 80

apr write arm 1（cmd5）:
A6 80 A5 04 05 03 20 02 01 9C EC
```

> 包内容以串口 `apr` 命令实际打印为准；换 nonce/时间/secret 时 CRC 会变。

## 5. 调试身份（框架 2.3）

```text
device_id     = e5d2a7c19f4b4c388a62d0b3f7e9c25a
device_secret = 3b7e1d9a5c04f28e6d8b0a47c2f9e513
product_id    = debug0
customer_id   = DD0000
fw            = 0.2.0
platform      = 0x01 (B 纯BLE)
```

cmd0 应答：nonce 回传 + device_id + product_id + customer_id + platform + fw + state + ota_state，共 38 字节 payload。

## 6. DP 点表

rd91 草拟点表见 [`rd91-dp-table.md`](rd91-dp-table.md)。`cmd4` 读、`cmd5` 写、`cmd6` 上报都用官方 `ref/dp_codec.c` 的 TLV。

当前值来源：

- `arm_state` / `link_bitmap` / `uptime_s` / `fw_version`：WB033 本地；
- `batt` / `charge_state` / `vehicle_state` / `alarm_state` / `fog_state`：暂为占位，G452 到货后由片间 UART 提供；
- `rssi`：暂 0，后续从 BLE 栈取。

## 7. 尚未实现

- cmd7/cmd8 OTA、cmd0A 恢复出厂；
- 正式 device_id/customer_id/secret 的 NVM 持久化（调试固件固定 state=0x02）；
- Hub 作为 central 连 Fob/Smoke；
- 1 条手机 + 2 条 Fob/Smoke 的并发（规范里“单连接”按你的要求忽略）。
