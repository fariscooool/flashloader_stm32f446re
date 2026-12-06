# YModem 协议与本项目实现说明

> 对应代码：[ymodem.c](../Flashloader/ymodem.c)、[ymodem.h](../Flashloader/ymodem.h)
> 依赖模块：[fl_crc.c](../Flashloader/fl_crc.c)、[fl_type.h](../Flashloader/fl_type.h)
> 适用场景：Flashloader 通过 UART 接收上位机下发的固件/数据镜像

---

## 1. 概述

YModem 是 XMODEM 的扩展协议，主要用于在串行链路上可靠地传输文件。相较 XMODEM，它增加了：

| 能力 | XMODEM | YModem |
| --- | --- | --- |
| 数据块大小 | 128 字节 | 128 字节（SOH）或 1024 字节（STX） |
| 校验方式 | 校验和 / CRC16 | CRC16（CRC-16/XMODEM） |
| 文件信息 | 无 | 起始帧携带文件名、文件长度等元数据 |
| 批量传输 | 不支持 | 支持（本实现仅支持单文件） |
| 结束标志 | 单个 EOT | EOT + 结束空帧 |

本项目实现的是 **YModem 接收端（Receiver）**，并做了以下工程化处理：

- 传输层与 UART 解耦：通过 `ym_io_t` 注入 `getc/putc/flush`，便于移植和单元测试。
- 数据落盘解耦：通过 `ym_sink_t` 以流式方式写入 Flash/暂存区，无需整包缓存到 RAM。
- 支持 128/1024 字节帧、CRC16 校验、序号回绕、超时重传、重复帧应答、CAN CAN 中止。
- 利用起始帧声明的文件长度裁剪最后一帧的填充数据。
- 提供进度回调 `progress(received, total)` 和看门狗喂狗挂点。

---

## 2. 协议符号介绍

### 2.1 线上控制字符

这些是真正出现在串口线上的字节值，定义在 [ymodem.c](../Flashloader/ymodem.c) 顶部：

| 符号 | 值 | 方向 | 含义 |
| --- | --- | --- | --- |
| `SOH` | `0x01` | 发送端 → 接收端 | 128 字节数据帧起始字节 |
| `STX` | `0x02` | 发送端 → 接收端 | 1024 字节数据帧起始字节 |
| `EOT` | `0x04` | 发送端 → 接收端 | 文件传输结束（End Of Transmission） |
| `ACK` | `0x06` | 接收端 → 发送端 | 正确接收，允许发送下一帧 |
| `NAK` | `0x15` | 接收端 → 发送端 | 接收错误，请求重发当前帧 |
| `CAN` | `0x18` | 双向 | 中止传输，连续两个 `CAN` 才生效 |
| `C` | `0x43` | 接收端 → 发送端 | 请求使用 CRC16 校验并开始传输 |
| `SUB` | `0x1A` | 发送端 → 接收端 | 填充字节（Ctrl-Z），仅出现在最后一帧的尾部填充中 |

补充说明：

- **`C`（0x43）** 既是 ASCII 字符 `'C'`，也是接收端唯一合法的“发起请求”符号。发送端收到 `C` 后才会使用 CRC16 模式发送。
- **`CAN CAN`** 必须连续出现两次（本实现第二次 `CAN` 需在 100 ms 内到达）才判定为中止，单个 `CAN` 会被忽略，避免噪声误触发。
- **`SUB`（0x1A）** 只用于填充，接收端不应把它当作有效数据；本实现依靠起始帧中的文件长度来裁剪。

### 2.2 本项目内部符号

以下符号只存在于代码内部，**不会出现在串口线上**，注意不要与线上字节混淆：

| 符号 | 值 | 含义 |
| --- | --- | --- |
| `YM_PKT_128` | `128` | 128 字节帧的数据区长度 |
| `YM_PKT_1K` | `1024` | 1024 字节帧的数据区长度 |
| `YM_T_EOT` | `0` | 内部帧类型：EOT（注意与线上 `EOT=0x04` 不同） |
| `YM_T_128` | `1` | 内部帧类型：128 字节数据帧 |
| `YM_T_1K` | `2` | 内部帧类型：1024 字节数据帧 |
| `YM_RES_OK` | `1` | 内部 I/O 结果：成功 |
| `YM_RES_TIMEOUT` | `0` | 内部 I/O 结果：超时 |
| `YM_RES_ABORT` | `-1` | 内部 I/O 结果：致命错误/中止 |
| `YM_NAME_MAX` | `64` | 文件名缓冲区长度（含结尾 `'\0'`） |

`ym_packet_t.type` 保存的是 `YM_T_*` 内部类型，而不是线上的 `SOH/STX` 原始字节。

### 2.3 CRC16 参数

YModem 使用的 CRC 是 **CRC-16/XMODEM**，实现在 [fl_crc.c](../Flashloader/fl_crc.c) 的 `fl_crc16()`：

| 参数 | 值 |
| --- | --- |
| 多项式 `poly` | `0x1021` |
| 初值 `init` | `0x0000` |
| 输入反射 `refin` | `false` |
| 输出反射 `refout` | `false` |
| 结果异或 `xorout` | `0x0000` |
| 标准校验值 `"123456789"` | `0x31C3` |

CRC 在帧中 **高字节在前** 发送，接收端按 `(crc_hi << 8) | crc_lo` 重组后比较。CRC 覆盖范围是 **整个数据区**（128 或 1024 字节，包含 `SUB` 填充），不包括 `SOH/STX`、序号和反码。

---

## 3. 协议帧介绍

### 3.1 数据帧格式

```
+-----------+-----------+-----------+---------------------+--------+--------+
| 帧头      | 序号 seq  | 反码 ~seq | 数据区 data          | CRC 高 | CRC 低 |
| SOH / STX | 1 Byte    | 1 Byte    | 128 或 1024 Bytes   | 1 Byte | 1 Byte |
+-----------+-----------+-----------+---------------------+--------+--------+
```

| 字段 | 长度 | 说明 |
| --- | --- | --- |
| 帧头 | 1 | `SOH(0x01)` 表示数据区 128 字节；`STX(0x02)` 表示 1024 字节 |
| 序号 | 1 | 从 `0x00` 开始递增，按 256 回绕（`0xFF` 之后回到 `0x00`） |
| 反码 | 1 | `seq ^ ~seq == 0xFF`，接收端必须校验 |
| 数据区 | 128 / 1024 | 有效数据，不足部分用 `0x1A` 填充 |
| CRC16 | 2 | CRC-16/XMODEM，高字节在前 |

整帧长度：

- 128 字节帧：`3 + 128 + 2 = 133` 字节
- 1024 字节帧：`3 + 1024 + 2 = 1029` 字节

### 3.2 起始帧（文件信息帧，seq = 0）

起始帧本质上是 **序号为 0 的数据帧**，通常使用 128 字节帧（`SOH`），其数据区是一个以 `NUL` 分隔的字符串序列：

| 偏移 | 字段 | 是否必需 | 说明 |
| --- | --- | --- | --- |
| 0 | 文件名 | 必需 | ASCII 字符串，以 `0x00` 结束 |
| N | 文件长度 | 必需 | 十进制 ASCII 字符串，以 `0x00` 结束 |
| N' | 修改时间 | 可选 | 八进制 ASCII，以 `0x00` 结束 |
| N'' | 文件模式 | 可选 | 八进制 ASCII，以 `0x00` 结束 |
| N''' | 序号 | 可选 | 某些实现会填充 |

标准起始帧示例（含义）：

```
SOH 00 FF "app.bin\0" "12345\0" "144631\0" "100644\0" ... CRC CRC
```

本实现只解析前两个字段：

- 文件名：遇到 `0x00` 结束，最多 `YM_NAME_MAX - 1 = 63` 个字符；
- 文件长度：跳过连续的 `0x00` 后解析十进制数字，遇到非数字停止；解析不到数字则 `declared_size = 0`，表示“长度未声明”。

### 3.3 结束空帧

文件传输结束、接收端应答 EOT 之后，发送端还会发送一个 **序号为 0 的空数据帧**：

```
SOH 00 FF 00 00 00 ... 00 CRC CRC
```

即数据区第一个字节为 `0x00`。接收端收到后回 `ACK`，表示整个批次（batch）结束。

本实现中：

- 起始阶段收到空文件名 → 直接 `ACK` 并按成功返回；
- 结束阶段收到空帧 → `ACK` 并结束批处理。

### 3.4 EOT 与 CAN CAN

**EOT（0x04）**：发送端完成文件后发送，不带序号和数据。常见兼容做法是接收端对**第一个 EOT 回 `NAK`**（让发送端重发 EOT，用于冲刷链路），对**第二个 EOT 回 `ACK`**。本实现由 `ym_cfg_t.eot_nak_first` 控制：

- `eot_nak_first = 1`：首个 EOT 回 `NAK`，第二个回 `ACK`（兼容 lrzsz）；
- `eot_nak_first = 0`：首个 EOT 直接回 `ACK`。

**CAN CAN（0x18 0x18）**：双向均可发起中止，接收端连续收到两个 `CAN` 即返回 `FL_EABORT`。本实现也提供 `ym_abort()` 主动发送 `CAN CAN` 中止发送端。

### 3.5 帧大小与填充规则

- 发送端可以在传输过程中自由切换 128 字节帧和 1024 字节帧，接收端必须两种都接受。
- 除最后一帧外，数据区应为满长度；最后一帧不足部分用 `0x1A`（SUB）填充。
- 接收端不能依赖填充内容判断有效数据长度，必须使用起始帧声明的文件长度裁剪。
- 若起始帧未声明长度（`declared_size = 0`），则每一帧都被视为全有效数据，由 `cfg->max_size` 兜底限制。

### 3.6 真实字节示例

**起始帧**（文件名 `app.bin`，长度 `12345`，128 字节帧）：

```
01 00 FF
61 70 70 2E 62 69 6E 00          ; "app.bin\0"
31 32 33 34 35 00                ; "12345\0"
00 00 ... 00                     ; 其余填充 0x00 至 128 字节
50 50                            ; CRC16 = 0x5050（高字节在前）
```

**数据帧**（序号 1，数据 `Hello YModem` + `0x1A` 填充，128 字节帧）：

```
01 01 FE
48 65 6C 6C 6F 20 59 4D 6F 64 65 6D   ; "Hello YModem"
1A 1A ... 1A                          ; 其余填充 0x1A 至 128 字节
7E CE                                 ; CRC16 = 0x7ECE（高字节在前）
```

> 上述 CRC 均可用 `fl_crc16()` 复算验证；CRC-16/XMODEM 的标准校验值为 `fl_crc16("123456789") == 0x31C3`。

---

## 4. 协议顺序

### 4.1 正常传输时序

```mermaid
sequenceDiagram
    participant S as 发送端PC
    participant R as 接收端Flashloader

    Note over R: ym_receive() 开始
    R->>S: C (0x43, 请求 CRC 模式)
    S->>R: SOH 00 FF | 文件名 0 长度 0 ... | CRC16
    R->>S: ACK
    R->>S: C (0x43, 请求第一个数据帧)

    loop 每个数据帧
        S->>R: SOH/STX seq ~seq | data | CRC16
        alt CRC 正确且序号匹配
            R->>S: ACK
        else CRC 错误 / 超时 / 序号错误
            R->>S: NAK
            S->>R: 重发当前帧
        else 重复帧（ACK 丢失）
            R->>S: ACK（丢弃重复数据）
        end
    end

    S->>R: EOT
    R->>S: NAK (eot_nak_first=1 时)
    S->>R: EOT
    R->>S: ACK
    R->>S: C (0x43, 请求结束空帧)
    S->>R: SOH 00 FF | 00 00 ... | CRC16
    R->>S: ACK
    Note over R: 批传输结束
```

### 4.2 接收端主流程

```mermaid
flowchart TD
    A[ym_receive 入口] --> B[参数检查]
    B -->|非法| E1[FL_EINVAL]
    B --> C[阶段1: 发送 C 等待起始帧]
    C -->|超时/重试耗尽| E2[FL_ETIMEOUT]
    C -->|CAN CAN / IO 致命| E3[FL_EABORT]
    C -->|收到 seq=0 起始帧| D[解析文件名与声明长度]
    D -->|文件名为空| F1[ACK 并返回 FL_OK]
    D --> E[ACK + 发送 C]
    E --> G{declared_size > max_size}
    G -->|是| E4[CAN CAN 返回 FL_EFULL]
    G -->|否| H[sink->begin 初始化落盘]
    H --> I[阶段2: 逐帧接收]

    I --> J[ym_read_packet]
    J -->|EOT| K{EOT 首次且 eot_nak_first}
    K -->|是| K1[NAK 后继续]
    K1 --> J
    K -->|否| K2[ACK]
    K2 --> K3{声明长度与实际一致}
    K3 -->|否| E5[CAN CAN 返回 FL_EIO]
    K3 -->|是| L[ym_close_batch: 发送 C 等待结束空帧]
    L --> M[ACK 结束空帧]
    M --> N[返回 FL_OK]

    J -->|超时/CRC 错/序号错| O{重试次数超限}
    O -->|否| O1[NAK 后继续]
    O1 --> J
    O -->|是| E6[CAN CAN 返回错误]
    J -->|CAN CAN| E3
    J -->|seq == expect| P[裁剪长度 写入 sink 更新 size]
    P --> Q[ACK 进度回调 喂狗]
    Q --> I
    J -->|seq == expect-1| R[ACK 丢弃重复帧]
    R --> I
```

### 4.3 分阶段说明

**阶段 1：握手与文件信息**

1. 接收端发送 `C`（0x43），请求以 CRC16 模式开始。
2. 发送端发送序号为 0 的起始帧（文件名 + 长度）。
3. 接收端校验帧头、序号反码、CRC16，并解析文件名和声明长度。
4. 接收端回 `ACK`，随后再发送一个 `C`，请求第一个数据帧。
5. 若文件名为空，视为“无文件/批结束”，回 `ACK` 并结束。

**阶段 2：数据帧传输**

1. 接收端维护期望序号 `expect`，初值为 1。
2. 每收到一帧：
   - 序号反码不合法或 CRC16 错误 → `NAK`，等待重发；
   - 序号等于 `expect` → 写入数据，`ACK`，`expect++`；
   - 序号等于 `expect-1` → 判定为重复帧（通常是上一个 `ACK` 丢失），回 `ACK` 但不重复写入；
   - 其它序号 → `NAK`，计入重试。
3. 每次成功接收后重置重试计数、清除 EOT 记录，并调用进度回调。

**阶段 3：结束**

1. 发送端发送 `EOT`。
2. 接收端按 `eot_nak_first` 策略应答：首次 `NAK`，再次 `ACK`。
3. `ACK` 之后核对“实际接收长度”与“声明长度”：
   - 声明长度为 0：跳过核对；
   - 不一致：发送 `CAN CAN` 并返回 `FL_EIO`。
4. 接收端发送 `C`，等待结束空帧（seq 0、首字节 0），收到后回 `ACK`，批传输结束。

### 4.4 异常与恢复策略

| 场景 | 接收端动作 | 代码返回/结果 |
| --- | --- | --- |
| 等待起始帧超时 | 重新发送 `C`，最多 `retry_max` 次 | `FL_ETIMEOUT` |
| 起始帧 CRC 错/序号非 0 | 回 `NAK`，重试 | 最终 `FL_ETIMEOUT` |
| 数据帧单字节超时 | 回 `NAK`，请求重发 | 超限后 `FL_ETIMEOUT` |
| 数据帧 CRC 错 | 回 `NAK`，请求重发 | 超限后中止 |
| 数据帧序号反码不合法 | 回 `NAK`，请求重发 | 超限后中止 |
| 重复数据帧 | 回 `ACK`，丢弃数据 | 继续接收 |
| 非预期序号 | 回 `NAK` | 超限后 `FL_EINVAL` |
| 收到 `CAN CAN` | 立即停止 | `FL_EABORT` |
| 收到的字节不是帧头（噪声） | 跳过，最多 64 字节 | 超过后 `FL_EINVAL` |
| 声明长度大于 `max_size` | 主动 `CAN CAN` | `FL_EFULL` |
| 实际长度与声明长度不一致 | 主动 `CAN CAN` | `FL_EIO` |
| `sink->begin/write` 失败 | 主动 `CAN CAN` | 透传 `sink` 返回码 |

### 4.5 超时模型

- `ym_cfg_t.char_timeout_ms` 是 **单字节接收超时**，不是整帧超时。
- 一帧最坏耗时为 `帧长 × char_timeout_ms`（例如 1029 字节 × 100 ms ≈ 103 s），配置时需要结合上位机波特率和重试次数评估。
- `retry_max` 同时用于起始帧等待和数据帧重试；起始帧循环次数为 `retry_max`，数据帧在 `++retry > retry_max` 时放弃。

---

## 5. 本实现详解

### 5.1 文件与依赖

| 文件 | 作用 |
| --- | --- |
| [ymodem.h](../Flashloader/ymodem.h) | 对外接口、I/O 抽象、sink 抽象、配置与文件信息结构 |
| [ymodem.c](../Flashloader/ymodem.c) | 帧解析、握手、数据接收、EOT/批结束处理 |
| [fl_crc.c](../Flashloader/fl_crc.c) | `fl_crc16()`（CRC-16/XMODEM）、`fl_crc32()` |
| [fl_type.h](../Flashloader/fl_type.h) | `fl_status_t` 统一返回码 |

依赖关系：

```
应用层
  └── ym_receive()
        ├── ym_io_t     （UART 适配）
        ├── ym_sink_t   （Flash/暂存适配）
        ├── fl_crc16()  （CRC 校验）
        └── fl_status_t （统一错误码）
```

### 5.2 核心数据结构

**`ym_io_t`：传输层抽象**

```c
typedef struct {
    int  (*getc)(uint32_t timeout_ms);  /* 0~255 字节; -1 超时; < -1 致命错误 */
    void (*putc)(uint8_t c);            /* 发送一个字节，默认阻塞 */
    void (*flush)(void);                /* 可为 NULL：丢弃接收缓冲 */
} ym_io_t;
```

约定：

- `getc` 必须在 `timeout_ms` 内返回，否则返回 `-1`；返回 `< -1` 表示底层致命错误，接收端会返回 `FL_EABORT`。
- `putc` 无返回值，默认其内部已处理忙等待/阻塞发送。
- `flush` 用于在回 `NAK` 后丢弃残留字节，避免把半帧当成下一帧。

**`ym_sink_t`：数据落盘抽象**

```c
typedef struct {
    fl_status_t (*begin)(void *ctx, uint32_t size_hint);
    fl_status_t (*write)(void *ctx, uint32_t offset, const uint8_t *data, uint32_t len);
    void        *ctx;
} ym_sink_t;
```

语义：

- `begin(ctx, size_hint)`：擦除/初始化目标区域，`size_hint` 为起始帧声明的长度（可能为 0）。
- `write(ctx, offset, data, len)`：把 `data` 写到目标区域的 `offset` 处，`len` 为本次有效长度。
- `offset` 单调递增，等于当前已接收的 `file->size`；重复帧不会重复调用 `write`。
- `write` 可能被调用多次，必须支持任意偏移写入（不要求对齐，除非底层自行处理）。
- 任一回调返回非 `FL_OK`，协议层会 `CAN CAN` 中止并原样返回该错误码。

**`ym_file_t`：文件信息**

| 字段 | 说明 |
| --- | --- |
| `name[YM_NAME_MAX]` | 文件名（NUL 结尾） |
| `declared_size` | 起始帧声明的长度，0 表示未声明 |
| `size` | 实际已写入的字节数（含非末帧的填充字节） |

**`ym_cfg_t`：配置参数**

| 字段 | 说明 | 建议 |
| --- | --- | --- |
| `max_size` | 允许接收的最大长度（字节） | 设为 APP 分区或暂存区大小 |
| `retry_max` | 起始帧/数据帧最大重试次数 | 5 ~ 10 |
| `char_timeout_ms` | 单字节接收超时（ms） | 100 ms @ 115200 足够 |
| `eot_nak_first` | 首个 EOT 是否回 `NAK` | 与 lrzsz 联调时置 1 |
| `progress` | 进度回调 `(received, total)` | 可为 NULL |

### 5.3 对外 API

| 函数 | 说明 |
| --- | --- |
| `fl_status_t ym_receive(const ym_io_t *io, const ym_sink_t *sink, const ym_cfg_t *cfg, ym_file_t *file)` | 接收一个文件，成功返回 `FL_OK`，失败返回对应错误码 |
| `void ym_abort(const ym_io_t *io)` | 主动发送 `CAN CAN` 并刷新输出，通知发送端中止 |

`ym_receive()` 参数非法（任一指针为 NULL 或 `io->putc` 为 NULL）时返回 `FL_EINVAL`。

### 5.4 内部函数职责

| 函数 | 职责 |
| --- | --- |
| `ym_get_byte(io, timeout_ms, out)` | 封装 `io->getc`，把 `-1` 映射为 `YM_RES_TIMEOUT`，其它负值映射为 `YM_RES_ABORT` |
| `ym_flush(io)` | 若 `io->flush` 存在则调用，丢弃接收缓冲 |
| `ym_abort(io)` | 发送两个 `CAN` 并 `flush` |
| `ym_read_packet(io, timeout_ms, pkt)` | 从字节流中同步一帧：识别 `SOH/STX/EOT/CAN`、校验反码与 CRC16、填充 `ym_packet_t` |
| `ym_wait_header(io, cfg, pkt)` | 循环发送 `C`，等待并校验序号为 0 的起始帧 |
| `ym_prase_header(data, len, file)` | 解析起始帧数据区：文件名 + 十进制长度 |
| `ym_close_batch(io, cfg, pkt)` | EOT 后发送 `C`，等待并应答结束空帧 |
| `ym_receive(io, sink, cfg, file)` | 组织完整状态机：握手 → 数据接收 → EOT → 批结束 |

### 5.5 `ym_read_packet()` 解析规则

逐字节读取，状态如下：

| 收到的字节 | 动作 |
| --- | --- |
| `SOH (0x01)` | 进入 128 字节帧解析，`len = 128` |
| `STX (0x02)` | 进入 1024 字节帧解析，`len = 1024` |
| `EOT (0x04)` | 立即返回一个 `YM_T_EOT` 帧（`len = 0`，`seq = 0`） |
| `CAN (0x18)` | 在 100 ms 内再读一个 `CAN` → `FL_EABORT`；否则忽略该字节 |
| 其它字节 | 计入噪声，连续噪声超过 64 字节 → `FL_EINVAL` |

进入数据帧解析后依次读取：

1. `seq`、`seq_inv`：校验 `(uint8_t)(seq ^ seq_inv) == 0xFF`，否则 `FL_EINVAL`；
2. `len` 个数据字节；
3. `crc_hi`、`crc_lo`：与 `fl_crc16(data, len)` 比较，不一致返回 `FL_ECRC`；
4. 全部通过后写入 `pkt->seq` 并返回 `FL_OK`。

> 说明：解析阶段**不校验序号是否等于期望值**，序号匹配由 `ym_receive()` 的主循环负责。

### 5.6 数据长度裁剪与写入

对每个被接受的数据帧：

```c
uint32_t len = pkt.len;
if (file->declared_size != 0) {
    uint32_t remain = file->declared_size - file->size;
    if (len > remain) {
        len = remain;
    }
}
```

- 若声明了长度，最后一帧只写入剩余有效字节，`SUB(0x1A)` 填充被裁掉；
- 每次写入前检查 `file->size + len > cfg->max_size`，超限则 `CAN CAN` 并返回 `FL_EFULL`；
- 写入成功后 `file->size += len`、`expect++`、回 `ACK`、调用 `progress()`。

### 5.7 返回值映射

| 返回值 | 触发条件 |
| --- | --- |
| `FL_OK` | 接收成功（起始阶段空文件名分支 / 正常批结束） |
| `FL_EINVAL` | 参数非法、噪声过多、序号反码错误、数据阶段重试耗尽 |
| `FL_ETIMEOUT` | 等待起始帧或数据帧超时且重试耗尽 |
| `FL_EABORT` | 收到 `CAN CAN`，或 `io->getc` 返回致命错误 |
| `FL_ECRC` | 单帧 CRC16 校验失败（外层会转为 `NAK` 重试） |
| `FL_EFULL` | 声明长度或累计写入超过 `cfg->max_size` |
| `FL_EIO` | 声明长度与实际接收长度不一致，或 `sink` 写入失败（透传） |
| `sink` 返回码 | `begin/write` 失败时原样透传 |

### 5.8 UART 适配示例

以下是适配 STM32 HAL 的参考写法（非现有工程代码，仅示意接口契约）：

```c
static int uart_getc(uint32_t timeout_ms)
{
    uint8_t ch;
    if (HAL_UART_Receive(&huart2, &ch, 1, timeout_ms) == HAL_OK) {
        return (int)ch;
    }
    return -1;  /* 超时 */
}

static void uart_putc(uint8_t c)
{
    HAL_UART_Transmit(&huart2, &c, 1, HAL_MAX_DELAY);
}

static void uart_flush(void)
{
    /* 丢弃软件环形缓冲区中的残留字节 */
}

static const ym_io_t g_ym_io = {
    .getc  = uart_getc,
    .putc  = uart_putc,
    .flush = uart_flush,
};
```

调用示例：

```c
ym_file_t file;
ym_cfg_t  cfg = {
    .max_size        = MCU_APP_SIZE,
    .retry_max       = 10U,
    .char_timeout_ms = 100U,
    .eot_nak_first   = 1,
    .progress        = on_progress,
};

fl_status_t st = ym_receive(&g_ym_io, &g_sink, &cfg, &file);
if (st != FL_OK) {
    /* 错误处理：复位、清空暂存区、上报等 */
}
```

### 5.9 看门狗

数据帧写入成功后保留了喂狗挂点：

```c
/* 喂狗 */
//ADD_DRIVER_HERE
//fl_port_wdg_feed();
```

移植时需要替换为实际的 `fl_port_wdg_feed()`（注意 [fl_crc.c](../Flashloader/fl_crc.c) 中的 CRC32 计算已经调用了 `bl_port_wdg_feed()`，两处命名需统一）。

---

## 6. 实现注意事项（重要）

以下内容是按当前 [ymodem.c](../Flashloader/ymodem.c) 逐行阅读得到的事实，**与第 4 章描述的目标协议行为存在偏差**，联调或移植前请重点确认（此前提到的 `==` 误用、漏写 `&`、长度裁剪方向等问题已修复，不再列出）：

| # | 位置 | 现状 | 影响 |
| --- | --- | --- | --- |
| 1 | `ym_receive()` 数据循环的重复帧判断<br>`else if (pkt.seq = (expect - 1))` | 使用了赋值 `=` 而不是比较 `==` | 会篡改 `pkt.seq`，且当 `expect-1 != 0` 时表达式恒为真，任意错误序号都会被当作重复帧 `ACK`；当 `expect == 1` 时 `expect-1 == 0`，真正的重复帧（seq 0）反而进入 `NAK` 分支 |
| 2 | `ym_receive()` 的 EOT 分支<br>`if (pkt.type == YM_T_EOT) { ... ym_close_batch(...); }` | 处理完批结束帧后没有 `return FL_OK;`，继续落入下面的 `if (pkt.seq == expect)` | EOT 帧的 `seq = 0`、`expect ≥ 1`，不会命中第一个分支；接着进入第 1 条的赋值判断，`expect-1 != 0` 时又被 `ACK` 一次，然后循环继续读包，最终以超时/中止错误返回，正常成功路径拿不到 `FL_OK` |
| 3 | `ym_close_batch()` | 无返回值，超时/重试耗尽或 `st != FL_OK` 时静默返回 | 调用方无法区分“批结束成功”和“结束帧丢失/CRC 错误” |
| 4 | `ym_wait_header()` | 把 `YM_T_EOT` 当作非法帧回 `NAK` | 正常协议中起始阶段也可能收到 EOT（如发送端无文件），当前会持续重试直至超时 |
| 5 | 起始帧文件名为空分支 | 回 `ACK` 后直接 `FL_OK` 返回 | 标准接收端此时应发送 `C` 等待下一个文件；当前实现因此不支持多文件批传输 |
| 6 | 重复帧分支 | 未重置 `retry` 计数 | 长时间只收到重复帧时可能提前触发重试上限 |
| 7 | `ym_prase_header()` 的 `for (n == 0; ...)` | 初始化表达式写成比较 | 依赖 `n` 在声明处已初始化为 0，可运行但有告警，语义不清晰 |
| 8 | `ym_prase_header()` 的 `file->name[++n] = '\0'` | 写到了 `n + 1` 位置 | 63 字符文件名时写 `name[64]`，越界 1 字节 |
| 9 | 单帧 CRC 错误返回值 `FL_ECRC` | 主循环将其与超时一并 `NAK` 重试 | 行为正确，但错误码不会透出给调用方 |

建议修复顺序：**1（数据正确性）→ 2（成功返回路径）→ 3/4/5（协议兼容性）→ 6/7/8（健壮性）**。

---

## 7. 联调与测试建议

### 7.1 上位机

Linux 下可用 lrzsz 的 YModem 发送端：

```bash
# 单文件 YModem 发送（1K 块 + CRC16）
sb app.bin
```

Windows 可使用支持 YModem 的串口工具（如 SecureCRT、Tera Term、Xshell）的“发送 YModem”功能。

### 7.2 建议测试用例

| 用例 | 预期 |
| --- | --- |
| 正常 1K 帧传输 | 所有数据正确写入，长度与声明一致，最终 `FL_OK` |
| 正常 128 帧传输 | 同上 |
| 混合 128/1024 帧 | 接收端不依赖固定帧长 |
| 末帧含 `0x1A` 填充 | 按 `declared_size` 正确裁剪 |
| 未声明长度（长度为 0） | 以 `max_size` 为上限接收全部数据 |
| 主动丢一个 ACK（重复帧） | 接收端 `ACK` 重复帧且不重复写入 |
| 翻转一帧数据位（CRC 错） | 回 `NAK` 后重传成功 |
| 中途断流 | 重试耗尽后 `CAN CAN` 并返回错误 |
| 上位机发送 `CAN CAN` | 立即返回 `FL_EABORT` |
| 声明长度大于 `max_size` | `FL_EFULL` |
| 实际长度小于声明长度 | `FL_EIO` |
| 文件名 63 字符 | 不发生越界写（当前实现需修复第 6 章第 8 条） |
| `fl_crc16("123456789")` | 返回 `0x31C3` |

### 7.3 单元测试思路

`ym_io_t` 与 `ym_sink_t` 都是函数指针注入，可直接在 PC 上构造字节流进行测试：

- 用内存缓冲区模拟 `getc`，可精确注入超时（返回 `-1`）、噪声、半帧、错误 CRC；
- 用内存数组模拟 `sink->write`，校验写入偏移与内容；
- 覆盖序号回绕（`0xFF → 0x00`）和 `expect-1` 重复帧。

---

## 8. 术语表

| 术语 | 含义 |
| --- | --- |
| Sender / Receiver | 发送端（上位机）/ 接收端（本 Flashloader） |
| Batch | 一次 YModem 传输会话，可包含多个文件（本实现仅单文件） |
| Start frame | 携带文件名和长度的起始帧（seq = 0） |
| Data frame | 携带文件内容的数据帧（seq ≥ 1） |
| End frame | 批结束空帧（seq = 0，首字节为 0） |
| Padding | 末帧用 `0x1A` 填充到固定长度 |
| Retry | 超时或错误后请求重发当前帧 |
| CAN CAN | 连续两个 `0x18`，表示中止传输 |
