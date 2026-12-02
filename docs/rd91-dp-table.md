# rd91 Hub DP 点表（草拟，debug0 / rd91hb）

> 依据：`Link-rules/DP业务点表.md` 的 dpid 分段与 TLV 规则。
> 本表是 **rd91 产品线草稿**，未评审；正式 `product_id` 待云端分配，调试固件用 `debug0`。
> 参考实现：`src/dp/dp_codec.c`（Link-rules `ref/dp_codec.c` 原样）。

## 1. 产品线

| 项 | 值 |
|---|---|
| 产品线 | rd91 汽车防盗烟雾中控 |
| 平台 | B 纯 BLE（0x01） |
| `power_profile` | battery（0） |
| 调试 PID | `debug0` |
| 正式 PID | 暂定 `rd91hb`（6 位小写，待云端分配/替换） |
| 客户编号 | 调试 `DD0000`；正式由产线烧录 |

## 2. 点位表

| dpid | DP 名 | 读写 | 类型 | TLV len | 单位/取值 | 角色 | 读全部 | 说明 |
|---:|---|---|---|---:|---|---|---|---|
| `0x01` | `batt` | R | u8 | 2 | %，0~100；当前 0xFF=未知 | — | Y | G452/电量计后续提供 |
| `0x02` | `fw_version` | R | u8[3] | 4 | 0.2.0 | — | Y | |
| `0x03` | `arm_state` | R | enum | 2 | 0 撤防 / 1 布防 | — | Y | |
| `0x04` | `vehicle_state` | R | enum | 2 | 0 unknown / 1 still / 2 moving | — | Y | 占位 |
| `0x05` | `alarm_state` | R | enum | 2 | 0 none / 1 shock / 2 intrusion / 3 tamper | — | Y | |
| `0x06` | `fog_state` | R | enum | 2 | 0 idle / 1 simulating / 2 done / 3 fault | — | Y | 占位 |
| `0x07` | `charge_state` | R | enum | 2 | 0 未充 / 1 充电中 / 2 充满 | — | Y | 占位 |
| `0x08` | `link_bitmap` | R | u8 | 2 | bit0 手机 / bit1 Fob / bit2 Smoke | — | Y | |
| `0x09` | `alert_bitmap` | R | u8 | 2 | 低电/超温/传感器故障/防拆 | `alert_state` | Y | |
| `0x0A` | `rssi` | R | i8 | 2 | dBm | — | Y | 暂 0 |
| `0x0B` | `uptime_s` | R | u32 | 5 | 秒 | — | Y | |
| `0x20` | `arm_cmd` | RW | enum | 2 | 0 撤防 / 1 布防 | — | N | cmd5 写，目标状态 |
| `0x21` | `alarm_mute` | RW | bool | 2 | 0/1 | — | Y | |
| `0x22` | `shock_sensitivity` | RW | u8 | 2 | 档位 | — | Y | |
| `0x23` | `voice_enable` | RW | bool | 2 | 0/1 | — | Y | |
| `0x24` | `radar_enable` | RW | bool | 2 | 0/1 | — | Y | |
| `0x25` | `report_interval_s` | RW | u32 | 5 | 秒 | `report_period` | Y | 当前 7200 |
| `0x26` | `fog_cmd` | RW | bool | 2 | 0/1 | — | N | 转发 Smoke 放烟 |
| `0x29` | `alarm_cmd` | RW | enum | 2 | 1 手动报警 / 2 取消静音 | — | N | bypass auth |
| `0x2A` | `fog_fault` | R | bool | 2 | 1 = 放烟 5s 无 Smoke 应答 | — | Y | |

> 手机侧聚合点 `0x0C~0x13`、`0x27/0x28` 见 [`fob-smoke-protocol.md`](fob-smoke-protocol.md)。

- 多字节整数一律小端。
- `TLV len = 1 + 值字节数`（dpid 占 1）。
- `arm_cmd` 是命令，不参与 `cmd4 dp_cnt=0` 读全部；点名读仍可返回当前值。

## 3. 和旧私有 TLV 的映射

旧私有协议（已废弃）的 dpid 直接沿用，方便对照：

| 旧 dpid | 旧名称 | 新 dpid | 新名称 |
|---:|---|---:|---|
| 0x01 | batt | 0x01 | batt |
| 0x02 | fw_version | 0x02 | fw_version |
| 0x03 | arm_state | 0x03 | arm_state |
| 0x04 | vehicle_state | 0x04 | vehicle_state |
| 0x05 | alarm_state | 0x05 | alarm_state |
| 0x06 | fog_state | 0x06 | fog_state |
| 0x07 | charge_state | 0x07 | charge_state |
| 0x08 | link_bitmap | 0x08 | link_bitmap |
| 0x09 | alert_bitmap | 0x09 | alert_bitmap |
| 0x0A | rssi | 0x0A | rssi |
| 0x0B | uptime_s | 0x0B | uptime_s |
| 0x20 | arm_cmd | 0x20 | arm_cmd |
| 0x21 | alarm_mute | 0x21 | alarm_mute |
| 0x22 | shock_sensitivity | 0x22 | shock_sensitivity |
| 0x23 | voice_enable | 0x23 | voice_enable |
| 0x24 | radar_enable | 0x24 | radar_enable |
| 0x25 | report_interval_s | 0x25 | report_interval_s |

## 4. 命令映射

- `cmd4` 读 DP：`dp_cnt=0` 返回所有 `读全部=Y` 的点；点名读只回已知点，未知跳过。
- `cmd5` 写 DP：官方 `dp_tlv_decode` 校验；任一项非法整条拒绝，`0x85` 空 payload；成功原样回显。
- `cmd6` 上报：`0x86` + DP TLV；`apr report` 发全部只读点，`apr evt` 发 arm/alarm/link/alert。
- `cmd0/cmd2/cmd3`：见 `apr-debug.md`。
