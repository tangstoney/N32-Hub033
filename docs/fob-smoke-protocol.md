# 烟罐 / 遥控器 BLE 协议与业务约定（草案 v0.1）

> 角色：Hub（WB033）对手机是 peripheral，对 Fob/Smoke 是 central。
> Fob/Smoke 都是 APR peripheral，复用 Link-rules 的 `0xFFF0/F1/F2`、A6/A5、cmd0/3/4/5/6、DP TLV。
> 调试 secret 统一 `3b7e1d9a5c04f28e6d8b0a47c2f9e513`；`customer_id=DD0000`；`platform=0x01`。

## 1. 名字与产品线

| 设备 | product_id | 广播名 |
|---|---|---|
| Hub（手机链路） | `debug0` | `APR-debug0-e9c25a` |
| Fob 遥控器 | `fob000` | `APR-fob000-<tail6>` |
| Smoke 烟罐 | `smk000`（兼容旧文档 `smoke0`） | `APR-smk000-<tail6>` |

- `tail6` = 各自 16 字节 `device_id` 尾 3 字节 hex；
- Hub 按 `APR-fob` / `APR-smk`（兼容 `APR-smoke0-`）前缀扫描并连接；
- demo 阶段不做生产端 `device_id` 烧录/白名单/NVS；`tail6` 只要自己生成、Hub 按前缀识别即可；
- Fob/Smoke 广播 31 字节：flags + `0xFFF0` + 名字 + `0xFFF4(state=0x02)`；扫描响应 `0xFFF3`；
- Fob/Smoke 只做 peripheral，不接受手机直连；手机只连 Hub。

## 2. Fob DP 表（product_id `fob000`）

| dpid | DP 名 | 读写 | 类型 | 说明 |
|---:|---|---|---|---|
| `0x01` | `batt_level` | R | enum | 0 满电 / 1 良好 / 2 低电量 |
| `0x02` | `link_state` | R | enum | 0 未连 Hub / 1 已连 Hub |
| `0x03` | `btn_event` | R | u8 | 最近一次按键：1~5，0=无 |
| `0x04` | `arm_state` | R | enum | 0 撤防 / 1 布防（Hub 下发后显示） |
| `0x05` | `fw_version` | R | u8[3] | |
| `0x20` | `arm_cmd` | RW | enum | Hub→Fob：0 撤防 / 1 布防（Fob 显示/LED） |

- Fob 每 **5s** 用 `cmd6/0x86` 上报 `batt_level` + `link_state`；
- 按键按下立即用 `cmd6` 上报 `btn_event`，然后清 0；
- Hub 收到后更新手机侧聚合 DP，并执行动作。

### 5 个按键（按 KEY01 原理图确认）

| 物理键 | MCU | 功能 | `btn_event` |
|---|---|---:|---:|
| KEY1 | PB1 | 布防 | 1 |
| KEY2 | PB2 | 撤防 | 2 |
| KEY3 | PB3 | 报警：主机先放语音，再让 Smoke 放烟 | 3 |
| KEY4 | PB4 | 取消报警/静音（一段时间，不撤防） | 4 |
| KEY5 | PB6 | 蓝牙配对 | 5 |

- 按下立即 `cmd6` 上报 `btn_event`，然后清 0；
- KEY3 是**手动报警**，bypass 授权模式；KEY4 是**静音**，不改变 `arm_state`；
- PB4/PB6 与 USART2 / LOG_USART1 复用，调试/生产时注意（以 KEY01 原理图为准）；
- 你之前列的“取消报警、报警”是功能顺序；物理 KEY3/KEY4 以原理图为准。

### Fob 硬件（KEY01）

| 项 | 引脚/器件 |
|---|---|
| MCU | N32WB033KEQ7 |
| 电池 | **CR2450** 纽扣电池（BAT1），不是 CR2032 |
| 电量 ADC | **PB10**，10K/10K 分压 |
| 指示灯 | **PC11** → Q1 → 红色 LED，高有效 |
| 按键 | KEY1 PB1 / KEY2 PB2 / KEY3 PB3 / KEY4 PB4 / KEY5 PB6 |

> Fob 只做 BLE peripheral；不需要显示屏；LED 用于布防/报警/配对提示。

## 3. Smoke DP 表（product_id `smk000`，兼容 `smoke0`）

| dpid | DP 名 | 读写 | 类型 | 说明 |
|---:|---|---|---|---|
| `0x01` | `batt_level` | R | enum | 0 满 / 1 良好 / 2 低 |
| `0x02` | `arm_state` | R | enum | 0 撤防 / 1 布防 |
| `0x03` | `fog_state` | R | enum | 0 idle / 1 simulating / 2 done / 3 fault |
| `0x04` | `smoke_alert` | R | u8 | 烟感/触发位图；无传感器可为 0 |
| `0x05` | `fw_version` | R | u8[3] | |
| `0x20` | `arm_cmd` | RW | enum | Hub→Smoke：0 撤防 / 1 布防 |
| `0x21` | `fog_cmd` | RW | bool | 写 1 触发放烟；Smoke 自动清 0 |

- Smoke 在 `arm_state` / `fog_state` / `batt_level` 变化时 `cmd6` 上报；
- `fog_cmd=1` → Smoke 进入 `fog_state=1`，完成后 `2`，失败 `3`；
- Hub 把 `fog_cmd` 从手机/Fob 转发给 Smoke。

> SMK 原理图（CAN01）里只有**放烟执行器**，没有烟感/防拆传感器；
> `smoke_alert` 固定 0（预留），业务上只做“接收放烟命令 + 回报执行状态”。

## 4. Hub 手机侧聚合 DP（product_id `debug0`）

| dpid | DP 名 | 读写 | 类型 | 来源 |
|---:|---|---|---|---|
| `0x0C` | `fob_batt` | R | enum | Fob `batt_level` |
| `0x0D` | `smoke_batt` | R | enum | Smoke `batt_level` |
| `0x0E` | `fob_alert` | R | u8 | Fob 告警/低电 |
| `0x0F` | `smoke_alert` | R | u8 | Smoke 告警/烟感 |
| `0x12` | `auth_mode` | R | bool | 1 = Fob/手机已连，自动触发被抑制 |
| `0x13` | `fob_btn` | R | u8 | 最近按键 1~5 |
| `0x26` | `fog_cmd` | RW | bool | 手机写 1 → Hub 转发 Smoke |
| `0x27` | `fob_fw` | R | u8[3] | |
| `0x28` | `smoke_fw` | R | u8[3] | |
| `0x29` | `alarm_cmd` | RW | enum | 1 手动报警（bypass auth）/ 2 取消报警/静音 |
| `0x2A` | `fog_fault` | R | bool | 1 = 放烟后 5s 内 Smoke 无 `fog_state` 应答 |

- 现有 `0x0A rssi`、`0x0B uptime`、`0x10 distance_m`、`0x11 near_unauth_cnt` 不变；
- 手机 `cmd4` 读全部能看到 Fob/Smoke 电量、按键、auth_mode；
- 变化时 Hub 用 `cmd6/0x86` 主动上报；
- 手机 `cmd5` 写 `fog_cmd=1` 会转发给 Smoke；
- 手机 `cmd5` 写 `alarm_cmd=1` 等价于按 Fob KEY3（手动报警、bypass auth）；
- 放烟后 5s 内没收到 Smoke 的 `fog_state` 上报 -> `fog_fault=1` 并 `cmd6` 上报。

## 5. 授权模式（已确认）

- **Fob 或手机连上 Hub** → `auth_mode=1`（两个都会置位）：
  - `arm_state` 不变（不自动撤防）；
  - 雷达入侵、烟感、**IMU impact 砸车**等**自动**报警、自动向 Smoke 发 `fog_cmd=1` → 抑制；
  - 手机/Fob 的**手动**报警、手动放烟、ARM/DISARM → 仍然生效。
- **Fob 和手机都断开** → `auth_mode=0`，自动报警/放烟恢复。
- 自动触发来源：G452 的雷达/烟感/IMU impact；手动来源：手机 `cmd5`/EVENT、Fob 按键。
- Fob KEY3（报警）和手机手动报警都 bypass `auth_mode`；Fob KEY4 静音只停声音，不撤防。

### Fob 按键到 Hub 的动作

| `btn_event` | Hub 动作 |
|---:|---|
| 1 布防 | `arm_state=1`；给 Fob/Smoke 下发 `arm_cmd=1`；手机上报 |
| 2 撤防 | `arm_state=0`；下发 `arm_cmd=0`；手机上报 |
| 3 报警 | **手动报警**：主机先放语音，再发 `fog_cmd=1` 给 Smoke；bypass 授权；手机上报 |
| 4 静音 | `alarm_mute=1`，停语音/报警一段时间（定时恢复），`arm_state` 不变 |
| 5 配对 | **断开当前 Fob 链路**，5s 后重新扫描配对（demo）；量产再做密钥交换/NVS |

## 6. 电量分级（已确认）

WB43x 数据手册：工作电压 **1.8–3.6V**（POR/BOR 约 1.8V），所以 3V 不是 MCU 硬下限。
Fob 用 **CR2450** 纽扣电池；按你的要求固定分级，不做实测标定：

| 等级 | `batt_level` | 电压 |
|---|---:|---|
| 满电 | 0 | ≥ 2.9V |
| 良好 | 1 | 2.6 ~ 2.9V |
| 低电量 | 2 | < 2.6V |

- Fob/Smoke 各测自己的电池；只上报枚举，不上报 mV；
- 量产前如果实测 BLE 峰值下有复位，再调阈值。

## 7. 关键帧约定

- `cmd0` 标识：Fob `APR-fob000`，Smoke `APR-smoke0`；应答带 device_id/product_id/customer_id/platform/fw/state/ota_state；
- `cmd3` 调试 secret 明文比对；
- `cmd4` 读全部/点名；`cmd5` 写；`cmd6` 上报；
- 所有 BLE 包是 A6，单包 `frag_sn=0x80`，`F=MTU-6`；
- Hub central 用自实现的 GATTC 客户端（`src/ble/fob/fob_central.c`），
  同时维护 **2 路** 会话（Fob + Smoke），不用 SDK 的单实例 RDTSC 客户端；
- 服务发现直接按 `0xFFF0` 取整张属性表，订阅 `0xFFF1`，写 `0xFFF2`；
- 若对端不回 `cmd0/cmd3`，800ms 超时后继续发 `cmd3`/`cmd4`（demo 兼容）。

## 8. 其它 AI 的模拟约定

- Fob/Smoke 端只要实现：APR 广播、FFF0/F1/F2、cmd0/cmd3、DP 表、cmd6 上报；
- 命令行模拟：
  - `fob set batt 0|1|2`
  - `fob btn 1..5`
  - `fob link 0|1`
  - `smoke set batt 0|1|2`
  - `smoke arm 0|1`
  - `smoke fog 1`
  - `smoke state`
- Hub 端会按名字扫描/连接、读 DP、写 `arm_cmd`/`fog_cmd`、收 `cmd6`。

## 9. 已确认 / 后续

已确认：

1. 5 个按键：KEY1 布防 / KEY2 撤防 / KEY3 报警 / KEY4 取消报警（静音） / KEY5 蓝牙配对。
2. 手机和 Fob 连上都置 `auth_mode=1`。
3. Smoke 只有放烟执行器，没有烟感；`smoke_alert` 固定 0。
4. 电量阈值固定 2.9 / 2.6。
5. `tail6` 由各自 `device_id` 生成，Hub 只按前缀识别。

暂不处理（demo 阶段）：

- 生产端的 `device_id` / `customer_id` / secret 烧录；
- 白名单 / NVS / 绑定；
- 量产配对流程和防伪；
- 真实雷达/烟感/G452 业务闭环。

> 配对 demo：Hub 长按 BT_CONNECT（PB10）或 Fob 按 KEY5 → Hub 主动断开 Fob，
> 5s 后重新扫描并连接。双方真正长按进入配对、cmd2/密钥交换、NVS 绑定留到量产。

这些等 demo 跑通、讨论完量产方案后再加；当前目标是把 Fob/Smoke 两个 AI 的模拟、Hub central、手机数据链路跑通。
