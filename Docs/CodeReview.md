# FlashLoader 代码全局审查报告

> 审查范围：框架、模块职责、核心逻辑、异常/掉电路径、配置布局、可简化点与可优化点。
> 本次审查仅做静态分析与临时目录验证，未修改任何软件源码。
> 验证方式：`arm-none-eabi-gcc -fsyntax-only` 语法检查、主机 GCC 编译运行现有 UART 测试、逐文件代码走查。

---

## 0. 总体结论

分层设计方向合理：

```text
main / app_main
      │
      ▼
flashloader_protocol ──► ymodem ──► fl_staging ──► fl_flash ──► fl_port
      │
      └──────────────► app_flashloader ──► fl_info ──► fl_flash
```

`ym_io_t` / `ym_sink_t` 依赖注入、InfoPage 双页轮转 + 记录 CRC + 递增序号、流式写入暂存区、按擦除单位擦写、CRC32 半字节查表等设计具备可维护基础。

但当前代码存在多处阻塞级缺陷：

1. **工程当前无法编译链接**；
2. 修复编译错误后，**YModem 接收、CRC 校验、Flash 驱动注入仍存在必然失败的逻辑错误**；
3. 看门狗接口存在空指针写风险；
4. 分区配置本身不成立，暂存区方案在内部 Flash 容量上无解；
5. 升级安全路径（校验后再搬运、下载中掉电）存在破坏旧 APP 的风险。

---

## 1. P0：阻塞级 / 必然出错的问题

### 1.1 工程当前无法编译链接

**位置：**

- [CMakeLists.txt](../CMakeLists.txt)
- [flashloader_protocol.c](../Flashloader/flashloader_protocol.c)
- [app_main.c](../App/app_main.c)

**问题：**

1. `CMakeLists.txt` 的 `target_sources` 没有加入 `Flashloader/flashloader_protocol.c`，而 `app_main.c` 调用了 `fl_proto_init()`、`fl_proto_run()`、`fl_proto_boot_window()`，链接必然失败。
2. `flashloader_protocol.c` 中 `cmd_download()` 被重复定义：
   - 第一次定义在第 132 行；
   - 第二次定义在第 165 行。
3. 第二个 `cmd_download()` 中把局部变量写错：
   - `fl_staging_init(&st)` 传入的是 `fl_status_t *`；
   - 后面的 `fl_staging_sink(&stg)` 和 `fl_staging_crc32(&stg)` 使用的 `stg` 未初始化。
4. `cmd_info()` 使用了未定义的宏：
   - `BL_FLASH_END_ADDRESS`
   - `BL_INFO_PAGE_END_ADDRESS`
   - `BL_INFO_PAGE_ERASE_SIZE`
   - `APP_A_END_ADDRESS`
   - `APP_B_END_ADDRESS`

**验证结果：**

已用 `arm-none-eabi-gcc -std=gnu11 -fsyntax-only` 验证，`flashloader_protocol.c` 触发 `redefinition of 'cmd_download'` 及上述宏未定义错误。

**影响：** 当前工程无法生成可执行固件。

---

### 1.2 Flash 驱动注入层必然失败

**位置：** [fl_port.c](../Flashloader/fl_port.c) `fl_port_flash_drv()`（约第 166 行）

**问题：**

1. 函数声明返回 `const fl_flash_drv_t *`，但**没有任何 `return` 语句**，属于未定义行为。
2. `FL_REGION_MCU` 分支错误写入 `fl_drv_t[FL_REGION_EXT]`，导致 MCU 驱动永远没有正确返回。
3. 没有设置驱动的 `start`、`size`、`erase_size` 字段。
4. 外部 Flash 读写擦失败全部返回 `FL_ENOTSUP`，语义错误，应为 `FL_EIO`。
5. 外部 Flash 驱动缺少 `erase_size`，`fl_staging` 获取擦除单位时会得到 0，直接返回 `FL_EIO`。
6. `fl_drv_t` 在每次获取驱动时重新填充，完全多余；`bsp_flash_drv()` 已经提供了完整驱动描述符。

**建议：**

- `FL_REGION_MCU` 直接返回 `bsp_flash_drv()`；
- 外部 Flash 使用静态驱动描述符，明确 `start`、`size`、`read/write/erase/erase_size/init`；
- 错误码统一映射为 `FL_EIO` / `FL_EBUSY` / `FL_ETIMEOUT`。

**影响：** 即使修复编译问题，Flash 抽象层也无法正常工作。

---

### 1.3 看门狗喂狗可能直接写空指针

**位置：**

- [main.c](../Core/Src/main.c) 中 `// MX_IWDG_Init();` 被注释；
- [fl_port.c](../Flashloader/fl_port.c) `fl_port_wdg_feed()`。

**问题：**

`MX_IWDG_Init()` 未执行时，全局 `hiwdg.Instance` 为 0。但 `fl_port_wdg_feed()` 仍然调用：

```c
HAL_IWDG_Refresh(&hiwdg);
```

`HAL_IWDG_Refresh()` 内部直接访问 `hiwdg.Instance->KR`，实际向地址 0 写数据，可能触发总线异常或 HardFault。

**调用范围非常大：**

- `fl_crc32_update()` 每处理 4096 字节调用一次；
- `ym_receive()` 每收到一包调用一次；
- `fl_proto_run()` 每次轮询调用；
- Flash 擦除流程每次擦完一扇区调用一次；
- 启动窗口等待循环调用。

**影响：** 第一次喂狗就可能崩溃；下载、菜单、CRC 校验路径全部受影响。

**建议：**

- 若启用 IWDG：在 `main.c` 中取消 `MX_IWDG_Init()` 注释，并核算最大阻塞时间（128KB 扇区擦除、CRC、外部 Flash 擦除、启动窗口），确保满足喂狗周期；
- 若不启用 IWDG：`fl_port_wdg_feed()` 必须直接返回空操作，或通过配置宏编译掉；
- 不应在 `Instance` 未初始化时调用 HAL 刷新接口。

---

### 1.4 UART 读取忽略 timeout 参数，YModem 必然频繁超时

**位置：** [fl_port.c](../Flashloader/fl_port.c) `fl_port_uart_getc()`（约第 42 行）

**问题：**

```c
int fl_port_uart_getc(uint32_t timeout_ms)
{
    uint8_t data = 0;
    if (bsp_uart_read_bytes(&data, 1)) {
        return (int)data;
    }
    return -1;
}
```

`timeout_ms` 完全未使用。环形缓冲区暂时没有数据时立即返回 `-1`。

115200 波特率下，一个字节间隔约 87µs，CPU 轮询速度远快于字节到达速度，YModem 按字节读取时会不断把正常的字节间隙误判为超时。

同时：

- `fl_proto_boot_window(5000)` 会变成 5 秒 100% CPU 忙等；
- `fl_proto_run()` 的 `in_ch(1000)` 也是立即返回，主循环空转。

**建议：**

按 `timeout_ms` 使用 `fl_port_tick_ms()` 做超时判断，在等待期间轮询 `bsp_uart_read_bytes()`，并可定期喂狗。超时返回 `-1`。

---

### 1.5 APP 镜像回读 CRC 使用了错误算法

**位置：** [app_flashloader.c](../Flashloader/app_flashloader.c) `region_crc32()`（约第 56 行）

**问题：**

```c
crc = fl_crc16_update(crc, buf, chunk);
...
*out = fl_crc32_final(crc);
```

暂存接收时累计 CRC32 使用的是 `fl_crc32_update()`，回读校验却用了 `fl_crc16_update()`，两者结果必然不一致。

**影响：**

- `fl_boot_register_image()` 基本必然返回 `FL_ECRC`；
- `fl_boot_apply_update()` 搬运后的 CRC 复核必然失败；
- `fl_boot_app_callable()` 的 APP CRC 校验失败；
- `app_image_intact()` 判定失效。

这是升级链路最直接的致命逻辑错误。

**建议：**

改为 `fl_crc32_update(crc, buf, chunk)`，并补充 CRC 一致性单元测试。

---

### 1.6 UART DMA 回调接收字节数计算错误

**位置：** [bsp_uart.c](../Bsp/bsp_uart.c) `HAL_UARTEx_RxEventCallback()`（约第 150 行）

**问题：**

```c
count = __HAL_DMA_GET_COUNTER(huart->hdmarx);
for(int i = 0; i < count; i++) {
    ring_buff_push(s_rx_buff[i]);
}
```

`__HAL_DMA_GET_COUNTER()` 返回的是 **DMA 剩余未传输计数（NDTR）**，不是已接收字节数。

例如缓冲区 2048 字节，收到 3 个字节时计数器为 2045，当前代码会把前 2045 字节全部压入环形缓冲区，其中大部分是无效数据。

**验证结果：**

使用临时 mock 补充 `RxEventType` 后运行 [test_bsp_uart.c](../tests/test_bsp_uart.c)，第 69 行 `bsp_uart_available() == 3` 断言失败，证实该问题。

**同时存在的 UART 问题：**

1. 回调只处理 `HAL_UART_RXEVENT_IDLE`，忽略 `HAL_UART_RXEVENT_TC`；连续流填满 DMA 缓冲时整段数据丢失。
2. `HAL_UART_ErrorCallback()` 只记录错误标志，不重新启动接收；一次 ORE/FE/NE 错误后 DMA 接收永久停止。
3. `bsp_uart_flush()` 在 DMA 仍活跃时 `memset(s_rx_buff, 0, ...)`，存在数据竞争，并且 DMA 缓冲中尚未提交的数据不会被丢弃，无法真正清空接收。
4. 现有 `tests/mocks/stm32f4xx_hal.h` 缺少 `RxEventType` 等字段，当前 `test_bsp_uart.c` 本身无法编译。
5. `bsp_uart_init()` 在 `RxState != READY` 时直接返回失败，没有中止并重启接收的能力。

**建议：**

- 使用回调参数 `size`（HAL 已计算本次已接收数量），或 `sizeof(s_rx_buff) - counter`；
- 处理 `IDLE` 和 `TC` 事件；
- 错误回调中清理错误标志并重启 `HAL_UARTEx_ReceiveToIdle_DMA()`；
- 更优方案是 DMA Circular 模式 + 记录上次位置，避免回调重开接收的丢字节窗口；
- `flush` 应中止并重启接收，或在 DMA 停止状态下安全清理。

---

### 1.7 分区配置本身不成立

**位置：** [config.h](../Flashloader/config.h)

**问题：**

1. `MCU_FLASH_SIZE` 仍为 `0x00800000`（8MB），实际 STM32F446RE 为 512KB（`0x00080000`）。
2. `MCU_APP_SIZE` 只减了一个 `MCU_INFO_PAGE_SIZE`，没有乘以 `FL_INFO_PAGE_COUNT`：
   ```c
   #define MCU_APP_SIZE (MCU_FLASH_SIZE - MCU_FLASHLOADER_SIZE - MCU_INFO_PAGE_SIZE)
   ```
   即使把总 Flash 改成 512KB，按当前公式也会比实际可用空间多 16KB。
3. `MCU_APP_END_ADDRESS` 直接等于 Flash 末尾，没有由 `MCU_APP_START_ADDRESS + MCU_APP_SIZE - 1` 推导。
4. `MCU_INFO_PAGE_END_ADDRESS` 只计算了一页大小，没有乘页数。
5. 内部暂存区默认值：
   - `MCU_BUFFER_START_ADDRESS = 0x00000000`
   - `MCU_BUFFER_SIZE = 0x08000000`
   明显是占位值，且会被当作 `FL_REGION_MCU` 地址处理，首次写入即失败。
6. 文档和注释声称有编译期布局自检，但 `config.h` 定义了 `FL_STATIC_ASSERT` 后没有任何布局断言。
7. `fl_info` 页地址使用 `MCU_INFO_PAGE_SIZE`，而 `MCU_APP_START_ADDRESS` 使用 `MCU_MIN_FLASH_PAGE_SIZE * FL_INFO_PAGE_COUNT`，如果用户修改 `MCU_INFO_PAGE_SIZE`，两者会不一致。

**架构层面的容量冲突：**

F446RE 总 Flash 512KB。按当前默认布局：

| 区域 | 起始 | 大小 |
| --- | --- | --- |
| Bootloader | 0x08000000 | 32KB（扇区 0~1） |
| InfoPage 双页 | 0x08008000 | 32KB（扇区 2~3） |
| APP | 0x08010000 | 剩余 448KB（扇区 4~7） |

剩余 448KB 与 APP 大小相同，**内部 Flash 无法再放一个与 APP 等大的暂存区**。

因此必须二选一：

1. 使用板载 GD25Q16（2MB SPI Flash）作为暂存区，启用 `FL_USE_EXT_FLASH=1`；
2. 缩小 APP 和暂存区，做真正的内部 AB 分区。

当前“`YM_MAX_SIZE = MCU_APP_SIZE` + 内部暂存区”的配置在容量上无法成立。

**建议：**

- 修正 `MCU_FLASH_SIZE`；
- 所有分区大小/结束地址从统一地址和大小推导；
- 真正加入 `FL_STATIC_ASSERT`，检查：
  - 各分区边界对齐擦除单位；
  - InfoPage 双页与 APP 不重叠；
  - APP 结束地址正确；
  - 暂存区与 BL/Info/APP 不重叠且不越界；
  - `YM_MAX_SIZE <= MIN(MCU_APP_SIZE, MCU_BUFFER_SIZE)`；
- 明确暂存区选型并在构建期锁定布局。

---

### 1.8 暂存区写入/校验缺少分区边界保护

**位置：**

- [fl_staging.c](../Flashloader/fl_staging.c)
- [app_flashloader.c](../Flashloader/app_flashloader.c) `fl_boot_register_image()` / `fl_boot_apply_update()`
- [fl_flash.c](../Flashloader/fl_flash.c) `fl_flash_range_ok()`

**问题：**

`fl_flash_range_ok()` 校验的是整个 Flash 驱动区域（整片内部 Flash 或整个外部 Flash），不是分区。

因此：

- `fl_staging` 写入时只根据 `MCU_BUFFER_START_ADDRESS` 加偏移，没有检查 `offset + len <= MCU_BUFFER_SIZE`；
- `fl_boot_register_image()` 检查的是 `size <= MCU_APP_SIZE`，没有检查 `MCU_BUFFER_SIZE`；
- `fl_boot_apply_update()` 同样只检查 `stg_size <= MCU_APP_SIZE`；
- `fl_staging` 第一次擦除时按 `addr - addr % unit` 向下对齐，如果暂存区起始地址未对齐擦除单位，会擦掉分区前的数据。

**建议：**

- 暂存区起始地址必须对齐擦除单位，并加编译期断言；
- `stg_begin()` 检查 `size_hint`，`stg_write()` 检查 `offset + len` 和顺序性；
- 在 `fl_staging` / `app_flashloader` 层显式校验缓冲区边界，不完全依赖底层整片范围检查。

---

### 1.9 YModem 头部文件名解析存在越界写

**位置：** [ymodem.c](../Flashloader/ymodem.c) `ym_prase_header()`（约第 201 行）

**问题：**

```c
file->name[++n] = '\0';
```

当文件名达到 `YM_NAME_MAX - 1`（63）个字符时，循环以 `n = 63` 退出，`++n` 变为 64，`file->name[64]` 越界 1 字节。

其他 YModem 问题：

1. `ym_receive()` 校验了 `io->putc`，但没有校验 `io->getc`，传入空指针会崩溃。
2. 头部的长度字段 `v = v * 10 + digit` 没有溢出检查。
3. 重试判断 `++retry > cfg->retry_max` 实际允许 `retry_max + 1` 次，与头部握手 `tries < retry_max` 不一致。
4. `ym_close_batch()` 在超时或部分错误时直接返回，`ym_receive()` 仍返回 `FL_OK`。
5. `ymodem.c` 和 `fl_crc.c` 直接调用 `fl_port_wdg_feed()`，未包含 `fl_port.h`（隐式声明警告），同时破坏了协议层与移植层解耦的设计。

**建议：**

- 修正 `name[n] = '\0'` 和长度字段起始偏移；
- 解析长度时做溢出保护，文件名强制在 `YM_NAME_MAX` 内以 NUL 结束；
- 校验 `io->getc != NULL`；
- 统一重试次数语义；
- 将喂狗改为回调或由 sink/上层负责。

---

## 2. P1：逻辑与可靠性缺陷

### 2.1 搬运前未复核暂存区，也未检查新镜像向量表

**位置：** [app_flashloader.c](../Flashloader/app_flashloader.c) `fl_boot_apply_update()`（约第 219 行）

**问题：**

`fl_boot_apply_update()` 在擦除 APP 区之前没有校验暂存区内容，只在搬运完成后校验 APP 区 CRC。

后果：

1. 暂存区数据损坏时，会先擦掉还能正常启动的旧 APP，写入坏数据，最后才返回 `FL_ECRC`；
2. 即使 CRC 正确，如果新固件向量表不合法（例如发错芯片型号的固件），同样会先破坏旧 APP；
3. 已实现的 `fl_boot_verify_staging()` 在整个工程中没有被调用，是闲置接口；
4. `vector_looks_valid()` 只校验 APP 区，没有校验暂存区。

**建议：**

在擦除 APP 之前完成：

- 暂存区长度检查；
- 暂存区向量表检查（起始 MSP / Reset 向量）；
- 暂存区 CRC32 校验。

全部通过后再进入擦除/搬运流程。

---

### 2.2 `begin_download()` 返回值被忽略，旧记录可能残留

**位置：** [flashloader_protocol.c](../Flashloader/flashloader_protocol.c) `cmd_download()`

**问题：**

```c
(void)fl_boot_begin_download();
```

如果清理旧 `READY` 记录的 `fl_info_commit()` 失败，下载流程仍然继续覆盖暂存区。此时 InfoPage 中仍保留旧的 `stg_size` / `stg_crc32` 与 `READY` 状态。下次启动会把被覆盖了一半的数据当成有效升级包搬运到 APP 区，破坏旧 APP。

同时 `FL_IMG_DOWNLOADING` 状态从未被写入，是状态机中的死状态。

**建议：**

- 下载前检查 `fl_boot_begin_download()` 的返回值，失败则中止下载并提示；
- 重新梳理状态机：将“APP 是否有效”和“暂存区下载/待搬运状态”分离，或明确 `DOWNLOADING` 是否保留。

---

### 2.3 恢复出厂/擦除暂存区与文档不一致且掉电不安全

**位置：** [app_flashloader.c](../Flashloader/app_flashloader.c) `fl_boot_factory_reset()`、`fl_boot_erase_staging()`

**问题：**

1. 函数注释和 README 说“擦 InfoPage + 暂存区”，实际还擦了 APP 区，文档与实现不一致。
2. 当前顺序是先擦 InfoPage，再擦 APP：
   - 擦完 InfoPage 后掉电，APP 仍有效，下次启动 `recover_from_app()` 会重建记录，恢复出厂不生效；
   - 擦 APP 中途掉电，InfoPage 已空，APP 被擦了一半，状态不一致。
3. `fl_boot_erase_staging()` 没有处理 `LOADING` 状态：
   - 擦除暂存区后记录仍为 `LOADING`；
   - 下次启动会从已擦除的暂存区搬运，最终把 APP 标成 `INVALID`。

**建议：**

- 统一文档与实现；
- 调整顺序：先擦 APP/暂存区，最后擦 InfoPage；或先写入明确的“清空/恢复出厂”记录；
- 擦除暂存区时同步恢复状态（参考 `begin_download()` 对 `LOADING` 的处理）。

---

### 2.4 满尺寸镜像续搬边界问题

**位置：** [app_flashloader.c](../Flashloader/app_flashloader.c) `copy_staging_to_app()` / `fl_boot_apply_update()`

**问题：**

`copy_staging_to_app()` 当累计进度达到 `FL_UPDATE_PROGRESS_STEP` 时提交 `load_progress`。如果镜像大小刚好是步长的整数倍，可能在拷贝结束前把 `load_progress` 提交为 `stg_size`。

若此时掉电，下次恢复时：

```c
start = MCU_APP_START_ADDRESS + load_progress;
```

当 `stg_size == MCU_APP_SIZE` 时，`start` 已等于 APP 区域末尾之外，`fl_flash_erase_size()` 返回 0，最终返回 `FL_EIO`，且会反复失败。

**建议：**

- 当 `load_progress >= stg_size` 时直接跳过擦除和拷贝，只做最终校验与状态提交；
- 最后一个进度提交点不要恰好落在 `stg_size`，或者显式处理该边界。

---

### 2.5 主循环初始化方式与错误处理问题

**位置：**

- [app_main.c](../App/app_main.c) `app_loop()`
- [app_flashloader.c](../Flashloader/app_flashloader.c) `fl_boot_jump()`
- [flashloader_protocol.c](../Flashloader/flashloader_protocol.c) `cmd_boot_app()`

**问题：**

1. `fl_boot_init()` 放在 `app_loop()` 循环中，每次进入循环都会重新初始化 Flash 驱动和加载 InfoPage。当前 `fl_proto_run()` 不返回，暂时只执行一次，但接口语义错误，后续维护容易踩坑。
2. `fl_boot_init()` 返回非 `FL_OK`、`fl_boot_apply_update()` 失败时没有向串口输出原因，用户无法判断升级失败原因。
3. `fl_boot_init()` 失败后仍继续调用 `fl_boot_update_pending()` / `fl_boot_app_callable()`，在驱动初始化失败时可能使用旧状态。
4. `fl_boot_jump()` 不检查镜像是否可启动，也不检查 `boot_tries` 提交结果。
5. `cmd_boot_app()` 在确认 APP 可启动之前就清零 `boot_tries`，失败也会多一次 Flash 写。
6. `fl_boot_app_callable()` 在 `FL_VERIFY_APP_CRC_ON_BOOT=1` 时每次调用都重算整个 APP CRC；主流程和菜单命令 5 会重复耗时。

**建议：**

- 初始化与启动决策只做一次，放入 `app_init()` 或单独的 `app_boot()`；
- 明确错误分支：初始化失败、搬运失败、不可启动分别打印状态并停留菜单；
- `cmd_boot_app()` 先检查向量表/CRC 是否可启动，再决定是否清零 `boot_tries`；
- 缓存一次启动周期内的 CRC 校验结果。

---

### 2.6 InfoPage 相关细节

**位置：** [fl_info.c](../Flashloader/fl_info.c)

**问题：**

1. `fl_info_load()` 用 `FL_ENOIMG` 同时表示“InfoPage 没有有效记录”和“没有可启动镜像”，语义重叠，调用方容易混淆。
2. `fl_info_erase_all()` 逐页擦除，擦完第一页后掉电仍保留第二页旧记录，无法保证原子清空，且会出现恢复出厂不彻底。
3. `fl_info_commit()` 每次写记录都擦除整个 16KB 扇区再写 64 字节；搬运阶段每 32KB 进度提交一次，升级一次 448KB 镜像约产生 14 次扇区擦除，对寿命和耗时都有影响（属于可优化项）。
4. `record_ok()` 只校验 `app_base` / `stg_base`，没有检查 `app_size`、`stg_size` 是否超过分区大小。
5. `fl_info_update()`、`fl_info_record_size()` 当前没有实际调用。

**建议：**

- 区分“无有效记录”和“无镜像”错误码；
- 擦除多页时提供明确语义（或先标记无效再擦）；
- 在 `record_ok()` 中增加分区大小合法性检查。

---

### 2.7 外部 Flash 与 BSP 细节

**位置：**

- [bsp_ext_flash.c](../Bsp/bsp_ext_flash.c)
- [bsp_spi.c](../Bsp/bsp_spi.c)
- [app_main.c](../App/app_main.c)

**问题：**

1. `bsp_ef_init()` 的返回值在 `app_init()` 中被忽略；若后续启用外部 Flash 暂存区，探测失败也不会阻止后续流程。
2. `fl_port.c` 中外部 Flash 驱动缺少 `erase_size`，失败返回 `FL_ENOTSUP`，外部暂存区当前实际不可用。
3. `app_init()` 无论 `FL_USE_EXT_FLASH` 是否为 0 都调用 `bsp_ef_init()`，进行 SPI 探测，属于无意义开销；若硬件未贴外部 Flash 还会浪费时间。
4. `bsp_config.h` 定义了 `SPI_CS_PIN / SPI_CS_PORT`，但 `bsp_ext_flash.c` 中直接硬编码 `GPIOB, GPIO_PIN_12`，配置重复。
5. `bsp_spi.c` 中 `SPI_RX_BUFFER_SIZE / SPI_TX_BUFFER_SIZE` 未使用。
6. `bsp_flash.c` 擦除后没有显式调用缓存刷新（写操作有 `FLASH_FlushCaches()`，但 erase-only 场景如清空暂存区/InfoPage 没有）。建议确认 ART 缓存行为并统一处理。
7. `fl_port_jump_to_app()` 中使用固定的 `BSP_FLASH_END_ADDR`，未考虑 `bsp_flash_init()` 按 FLASH_SIZE 寄存器裁剪容量后的实际 `s_size`。

---

### 2.8 其他小问题

- `vector_looks_valid()` 只校验复位向量是否落在整个 APP 分区内，没有限制在记录中的 `app_size` 内。
- `recover_from_app()` 将整个 `MCU_APP_SIZE` 当成镜像长度计算 CRC，虽然能工作，但每次启动恢复都扫描整片 APP 区，且记录的 `app_size` 永远等于分区大小。
- `fl_staging_init()` 和 `stg_begin()` 重复初始化 CRC/erased_until，逻辑可合并简化。
- `fl_port_init()`、`fl_port_system_reset()` 为空实现，接口形同虚设。
- `fl_boot_state_name()` 已实现但 `cmd_info()` 没有使用；`cmd_info()` 目前只打印分区，未打印镜像状态/记录内容。
- `fl_info_record_t` 中的 `flags`、`reserved0`、`img_flags`、`reserved1` 目前为保留字段，注意后续使用需同步更新结构体静态断言。

---

## 3. 可化繁为简的地方

### 3.1 统一初始化入口

目前初始化分散在：

- `main.c` 的 `MX_*_Init()`；
- `app_init()` 中的 `LOG_INIT()`、`bsp_ef_init()`、`fl_proto_init()`；
- `fl_port_init()`（空实现）；
- `app_loop()` 中每次循环的 `fl_boot_init()`。

建议：

- `MX_*_Init()`：仅 CubeMX 外设基础初始化；
- `fl_port_init()`：完成端口资源（UART、可选外部 Flash、看门狗）；
- `fl_boot_init()`：只负责绑定 Flash 驱动、加载 InfoPage；
- `app_init()`：一次性组合调用；
- `app_loop()` 不再重复初始化。

### 3.2 删除死配置与死外设

- **TIM6** 已初始化但从未启动，`fl_port_tick_ms()` 实际使用 `HAL_GetTick()`。TIM6 是死配置，可删除或在 CubeMX 中关闭。
- **SPI2**：`FL_USE_EXT_FLASH=0` 时仍初始化并探测外部 Flash，应在宏关闭时跳过，或将外部 Flash 作为默认暂存区。
- **IWDG**：要么真正启用并核算超时，要么移除所有喂狗调用。
- **SPI2 IRQ**：目前驱动全部为轮询，`SPI2_IRQn` 在 CubeMX 中配置为开启（优先级 0），未使用；可在 `.ioc` 中关闭以简化。

### 3.3 精简未使用接口

可删除或真正接入：

- `fl_info_update()`
- `fl_info_record_size()`
- `fl_boot_verify_staging()`（应被 `apply_update` 使用）
- `fl_boot_state_name()`（应被 `cmd_info` 使用）
- `fl_port_init()`、`fl_port_system_reset()`（实现或删除）
- `bsp_flash_get_size()`、`bsp_flash_drv()`（若 `fl_port_flash_drv()` 直接返回 `bsp_flash_drv()`，保留一个入口即可）
- `fl_port.c` 中未使用的 `uart_putc_error_cnt`
- `bsp_uart.c` 中未使用的 `rx_position`
- `bsp_spi.c` 中未使用的 `SPI_RX_BUFFER_SIZE / SPI_TX_BUFFER_SIZE`

### 3.4 协议层与看门狗解耦

`fl_crc.c`、`ymodem.c` 不应直接依赖 `fl_port_wdg_feed()`：

- 可在 `ym_cfg_t` 中增加喂狗回调；
- 或由 `fl_staging` 的 sink 在写/擦内部喂狗；
- CRC 模块通过回调参数喂狗，或在调用方循环中喂狗。

这样可恢复模块可测试性，避免隐式声明和头文件耦合。

### 3.5 简化状态机

当前 `FL_IMG_EMPTY / DOWNLOADING / READY / LOADING / VALID / INVALID` 同时承担“APP 是否有效”和“暂存区进度”两个维度，导致：

- `FL_IMG_DOWNLOADING` 从不写入；
- `begin_download()` 需要试探性恢复旧状态；
- `erase_staging()` 未处理 `LOADING`；
- `factory_reset()` 语义模糊。

建议拆分为：

- APP 状态：`EMPTY / VALID / INVALID`
- 暂存区状态：`EMPTY / DOWNLOADING / READY / LOADING`

或者明确保留单状态机但补全所有状态转移和边界处理。

### 3.6 单一分区配置源

将布局参数集中为少量基础变量推导，并在 `config.h` 中真正加入 `FL_STATIC_ASSERT` 校验：

- 各分区起止地址与擦除单位对齐；
- 各分区互不重叠、不越界；
- `MCU_APP_END_ADDRESS = MCU_APP_START_ADDRESS + MCU_APP_SIZE - 1`；
- InfoPage 总大小 = `MCU_INFO_PAGE_SIZE * FL_INFO_PAGE_COUNT`；
- `YM_MAX_SIZE <= MIN(MCU_APP_SIZE, MCU_BUFFER_SIZE)`。

---

## 4. 可优化的地方

### 4.1 UART 接收方案

当前是 Normal DMA + 每次 IDLE 重启 + 回调内关中断拷贝最多 2KB 数据。

优化方向：

- 改为 DMA Circular 模式，记录上次消费位置，在 IDLE/HT/TC 时推进读取；
- 或至少：
  - 使用 `size` 参数计算本次接收量；
  - 处理 `TC`；
  - 错误回调中重启接收；
  - `flush` 中止并重启接收。

### 4.2 UART 发送

`fl_port_uart_putc()` 每个字节调用一次阻塞式 `HAL_UART_Transmit(..., 100ms)`。菜单和 YModem 进度输出会产生大量单字节 HAL 调用。

建议：

- 提供发送缓冲或批量写接口；
- 字符串输出合并为一次 `bsp_uart_write_bytes()`；
- 避免在中断上下文中进行阻塞发送。

### 4.3 CRC 性能

当前 CRC32 为 64 字节半字节查表，每字节 8 次查表/移位。每次校验 448KB 镜像耗时较明显。

可选优化：

- 改为 256 项 1KB 查表；
- 增大 `FL_COPY_CHUNK`，减少调用次数；
- `region_crc32()` 与 `copy_staging_to_app()` 各自有一个 512 字节静态缓冲，可合并共享；
- 硬件 CRC 外设需注意 F4 CRC 外设默认反射/初始化/异或方式与 IEEE 802.3 不完全一致，不建议在未验证等价性的情况下直接替换。

### 4.4 外部 Flash 擦除

`bsp_ef_erase_range()` 对每个 4KB 扇区单独发擦除命令。清空 2MB 暂存区需要 512 次擦除。

可优化为：

- 对完整 64KB/32KB 对齐区间使用 `EF_CMD_BLOCK_ERASE_64K/32K`；
- 首尾非对齐部分再用 4KB 扇区擦除。

### 4.5 InfoPage 写入频率

搬运进度每 32KB 提交一次，每次擦除一个 16KB 扇区写 64 字节。

可根据风险/耗时权衡：

- 增大 `FL_UPDATE_PROGRESS_STEP`；
- 或在单页内追加多条记录，页满才切换并擦除，降低擦除次数；
- 需同步调整加载时的择优逻辑。

### 4.6 栈空间

`ym_receive()` 中 `ym_packet_t` 约 1028 字节在栈上，而链接脚本 `_Min_Stack_Size = 0x400`（1KB）。

建议：

- 将 packet 缓冲改为静态/单例；
- 或提高 `_Min_Stack_Size` 并检查中断嵌套/调用链栈需求。

### 4.7 启动期校验策略

`FL_VERIFY_APP_CRC_ON_BOOT=1` 时每次 `fl_boot_app_callable()` 都全量校验 APP，且存在重复调用。

可优化：

- 在一次启动流程中缓存校验结果；
- 或仅在升级后的首次启动强制校验，正常启动依赖 `boot_tries` 守卫；
- 需根据安全需求权衡。

### 4.8 测试体系

当前 `tests/` 未接入 CMake/CI，且：

- `test_bsp_uart.c` 的 mock 缺字段，当前编译失败；
- `test_app_vector.c` 直接 `#include "app_flashloader.c"`，只 stub `fl_flash_read`，其余依赖无法独立链接；
- `fl_crc.c` / `ymodem.c` 直接引用 `fl_port_wdg_feed()`，主机测试需额外 stub。

建议先完成模块与端口层解耦，再建立独立测试目标，重点覆盖：

- CRC16/CRC32 与标准向量一致性；
- YModem 正常传输、重传、重复帧、CAN 中止、超时、声明长度不一致；
- InfoPage 双页切换、序号回绕、掉电恢复；
- 暂存区跨页擦写、越界拒绝；
- 搬运续传（含满尺寸边界）、CRC 失败、向量表非法。

---

## 5. 建议修复顺序

1. **修复编译**：将 `flashloader_protocol.c` 加入 CMake、删除重复 `cmd_download()`、修正宏定义；修正 `fl_port_flash_drv()`。
2. **修复布局**：修正 `MCU_FLASH_SIZE`、`MCU_APP_SIZE`、`MCU_APP_END_ADDRESS`、InfoPage 结束地址，明确暂存区是外部 Flash 还是内部 AB 分区，并加入编译期布局断言。
3. **修复运行关键路径**：
   - 看门狗空指针；
   - `fl_port_uart_getc()` 超时实现；
   - `region_crc32()` 使用 `fl_crc32_update()`。
4. **修复 UART 接收**：纠正 DMA 计数，处理 TC，错误回调重启接收，修正 flush；让 `test_bsp_uart.c` 通过。
5. **修复 YModem 解析**：文件名越界、空指针校验、长度溢出、重试语义。
6. **强化升级安全**：
   - `apply_update` 前校验暂存区 CRC32 和向量表；
   - 检查 `begin_download()` 返回值；
   - 处理 `LOADING` 状态下的擦除；
   - 修复满尺寸续搬边界；
   - 明确恢复出厂顺序。
7. **简化与优化**：统一初始化、删除死代码/死外设、UART 环形 DMA、批量发送、CRC/外部 Flash 擦除优化、测试接入。

---

## 6. 已确认的验证结果

| 验证项 | 命令/方式 | 结果 |
| --- | --- | --- |
| `flashloader_protocol.c` 语法检查 | `arm-none-eabi-gcc -fsyntax-only` | 失败：`cmd_download` 重定义、多个宏未定义 |
| `fl_port.c` 编译 | `arm-none-eabi-gcc -c -Wall -Wextra` | 警告：`timeout_ms` 未使用、 `fl_port_flash_drv` 无返回值 |
| `UART` 主机测试 | 临时补充 mock 字段后 GCC 编译运行 | 失败：`bsp_uart_available() == 3` 断言失败 |
| 工程链接 | 静态检查 CMake 源文件列表 | `app_main.c` 的 `fl_proto_*` 无对应目标文件，链接会失败 |

> 备注：以上验证均在临时目录进行，未改动仓库源码；临时产物已清理。
