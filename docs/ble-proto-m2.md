# BLE 私有协议 M2：A6/A5 + HELLO/ARM/STATUS（手机联调）

> **已废弃（2026-12-01）**：本文件是旧自造 `N32-Hub` / `0xFFE0` / `0x01~0x70` 协议。
> 现按公司 `Link-rules` APR 规范实现，见 [`apr-debug.md`](apr-debug.md) 和
> [`rd91-dp-table.md`](rd91-dp-table.md)。

> 依据：`docs/近场链路-私有协议.md`
> 代码：`src/proto/proto_codec.c`（A5/A6/CRC8）、`src/proto/hub_proto.c`（命令层）
> 传输：FFE2 写入 → 协议层 → FFE1 notify 应答；FFE0 服务不变。

## 1. 已实现

| 请求 | 应答 | 说明 |
|---|---|---|
| `0x01` HELLO | `0x81` HELLO_ACK | proto_ver/device_type/fw/caps/batt/state |
| `0x10` ARM | `0x90` ARM_ACK | Hub 本地 armed=true |
| `0x11` DISARM | `0x91` DISARM_ACK | Hub 本地 armed=false |
| `0x20` STATUS_REQ | `0xA0` STATUS_RSP | TLV：batt/fw/arm/link/uptime |
| `0x30` EVENT | `0xB0` EVENT_ACK | 接收手机 EVENT；设备主动上报见 2.5 |
| `0x50` HEARTBEAT | `0xD0` HEARTBEAT_ACK | 回 armed 状态 |
| `0x60` TIME_SYNC | `0xE0` TIME_SYNC_ACK | 保存 unix（无 RTC） |
| 其他请求 | 原 cmd\|0x80 | result=0xFF |

- A6 分片大小固定 **17 字节**（MTU 23 时 GATT 载荷 20，A6 开销 3）；
- 应答超过 17 字节会自动分多片，手机侧要按 `frag_sn` 重组；
- 当前没有 G452，`armed`/`status` 是 Hub 本地占位；G452 到货后再把状态和命令转过去。

## 2. 手机联调（nRF Connect Android）

1. 烧 `BOARD=hub` 或 `BOARD=stb` 固件（BLE 代码两边共用）；
2. 扫描并连接 **`N32-Hub`**；
3. 展开服务 **`0xFFE0`**；
4. 打开 **`0xFFE1`** 的 Notify（三个下箭头）；
5. 往 **`0xFFE2`** 写下面的十六进制（Write 或 Write Without Response 都行）。

### 2.1 HELLO

写入：

```text
A6 80 A5 01 01 05 01 00 00 01 00 95 BF
```

预期串口：

```text
[ble] rx 13: A6 80 A5 01 01 05 01 00 00 01 00 95 BF
[proto] rx seq=1 cmd=0x01 len=5
[proto] tx cmd=0x81 seq=1 len=14
```

预期 FFE1 notify（单包）：

```text
A6 80 A5 01 81 09 01 01 00 02 00 03 00 FF 00 DE 4A
```

解码：`cmd=0x81`、payload=`01 01 00 02 00 03 00 FF 00`
→ proto_ver=1、device_type=Hub、fw=0.2.0、caps=0x0003、batt=0xFF(未知)、state=0。

### 2.2 ARM / DISARM

```text
ARM     : A6 80 A5 02 10 00 30 0B
DISARM  : A6 80 A5 03 11 00 4E 0B
```

预期 `[proto] tx cmd=0x90/0x91`，FFE1 收到 `A6 80 A5 <seq> 90 01 00 ...`。

### 2.3 STATUS

```text
A6 80 A5 04 20 01 00 10 31
```

预期 `cmd=0xA0`；TLV 约 20 字节，A6 会分 2 片，FFE1 连续两条 notify。
串口会打印：

```text
[proto] rx seq=4 cmd=0x20 len=1
[proto] tx cmd=0xA0 seq=4 len=25
```

TLV 内容（uptime 随运行时间变化）：

```text
01 02 FF          batt=0xFF
02 04 00 02 00    fw=0.2.0
03 02 00          arm_state=0
08 02 01          link_bitmap=0x01(手机)
0B 05 <u32 LE>    uptime_s
```

### 2.4 HEARTBEAT / TIME_SYNC

```text
HEARTBEAT : A6 80 A5 05 50 04 00 00 00 00 43 8A
TIME_SYNC : A6 80 A5 06 60 0A 00 00 00 00 00 00 00 00 00 00 56 F1
```

分别回 `0xD0`（1 字节 armed）和 `0xE0`（1 字节 result=0）。

### 2.5 EVENT 主动上报（设备→手机）

串口输入：

```text
evt panic
evt smoke
evt shock
evt tamper
```

手机 FFE1 会主动收到（seq 从 0x80 开始，每次 +1）：

```text
panic  : A6 80 A5 80 30 01 01 DC 31
smoke  : A6 80 A5 80 30 01 02 D5 31
shock  : A6 80 A5 80 30 01 03 D2 31
tamper : A6 80 A5 80 30 01 04 C7 31
```

串口同时打印每条 A6：

```text
[proto] tx pkt 9: A6 80 A5 80 30 01 01 DC 31
[ble] notify 9 -> conidx 0
[proto] tx cmd=0x30 seq=128 len=6
```

> 上面的帧是上电后第一条 EVENT（seq=0x80）；连续发多条时 seq 会递增，以串口打印的 `tx pkt` 为准。

## 3. 串口自检

Hub 版控制台（`BOARD=hub`）：

```text
proto                # armed / rx / bad
proto hello          # 打印上面那条 HELLO A6 十六进制
proto selftest       # A5/A6 编解码往返，应打印 PASS
```

## 4. 错误处理

- 首字节不是 `0xA6`、A6 CRC 错、A5 校验错：丢包并打印
  `[proto] bad A6/CRC` 或 `[proto] bad A5`；
- 当前**不主动断开**（协议文档要求断开）；等 GATT 断开接口接上后再补；
- 10 秒收不齐的分片会自动清空重组缓冲。

## 5. 验证记录表

| 项目 | 期望 | 实测 |
|---|---|---|
| HELLO 单包 | 回 0x81，fw=0.2.0 | ✅ 2026-12-01 手机 FFE1 与 ACK 一致 |
| ARM/DISARM | 回 0x90/0x91 | ✅ ARM；DISARM 待测 |
| STATUS | 回 0xA0，TLV 正确 | ✅ 20+11 两片，手机 Log 可见 |
| 多片重组 | FFE1 两条拼回 A5 | ✅ STATUS 25 字节 |
| CRC 错 | 丢弃 + 串口 bad | 待测 |
| 裸 A5 写入 | 丢弃 + 串口 bad | 待测 |
| EVENT 主动上报 | 手机收到 0x30 | 已实现/已烧录，待手机确认 |

> 2026-12-01：**手机 ↔ Hub 这条链路已验证**（广播/连接、FFE0/E1/E2、HELLO/ARM/STATUS、多片重组）。
> **Hub 作为 central 连 Fob/Smoke 尚未实现**；1 slave + 2 master 并发、G452 转发也还没做。
