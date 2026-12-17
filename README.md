# flashloader_stm32f446re

STM32F446RET6 Flashloader —— 通过串口 YModem 接收固件、写入外部 Flash 暂存区、校验后再搬运到 APP 区的 Bootloader。

> **当前状态：功能整理完成，已通过编译与上位机联调测试。**
> 下载 / 校验 / 安装 / 启动 / 恢复出厂全流程、外部 Flash 暂存区、InfoPage 记录、串口菜单与 PC 上位机均已实现。

## 1. 功能概述

| 能力 | 说明 |
| --- | --- |
| 串口菜单 | 通过 USART1 交互，选择下载 / 安装 / 启动 / 恢复出厂等操作 |
| YModem 下载 | 接收 128 B / 1 KB 数据帧，CRC-16/XMODEM 校验，支持超时重传、重复帧应答、`CAN CAN` 中止 |
| 流式落盘 | 接收过程中按擦除单位边收边写外部 Flash 暂存区，不需要在 RAM 中缓存整个镜像 |
| 镜像校验 | 接收同时累计 CRC-32（IEEE 802.3），结束后回读暂存区复算确认 |
| 掉电安全元数据 | InfoPage 存 64 B 记录，自带 CRC32 + 递增序号，写前回读校验；代码支持多页轮转（当前配置为 1 页） |
| 断点续搬 | 每搬运 32 KB 持久化一次 `load_progress`，搬运中途掉电可从断点继续，不破坏还能启动的旧 APP |
| 启动守卫 | `boot_tries` 计数 + 向量表/CRC 检查，APP 连续 3 次未确认启动则停在 Bootloader |
| 上电启动窗口 | APP 可启动时上电等待 5 秒，任意键进入串口菜单，否则自动跳转 APP |
| 外部 Flash 暂存区 | GD25Q16E（2 MB，SPI2）作为 APP_B 暂存区，默认划出 32 KB |
| PC 上位机 | `host/` 提供 Python + PySide6 上位机，封装菜单命令与 YModem 发送 |

## 2. 硬件平台

| 项 | 配置 |
| --- | --- |
| MCU | STM32F446RET6（Cortex-M4F，512 KB Flash，128 KB SRAM，LQFP64） |
| 时钟 | HSE 8 MHz，PLL：M=4 / N=160 / P=2，SYSCLK 160 MHz，APB1/APB2 = 40 MHz |
| 调试串口 | USART1：PA9 (TX) / PA10 (RX)，115200 8N1。RX 使用 DMA2_Stream2 + IDLE 空闲中断（`HAL_UARTEx_ReceiveToIdle_DMA`）写入 4 KB 环形缓冲；TX 为阻塞发送 |
| 外部 Flash | GD25Q16E（16 Mbit / 2 MB，SPI NOR）：SPI2 主机 PB13 (SCK) / PB14 (MISO) / PB15 (MOSI)，PB12 作为片选（低有效），SPI2 约 20 Mbit/s，轮询方式访问；上电通过 JEDEC ID（`C8 40 15`）校验器件 |
| 时基 | 使用 HAL SysTick（`HAL_GetTick()`）提供毫秒节拍；TIM6 已在 CubeMX 中配置但当前未作为时基使用 |
| 看门狗 | IWDG 已启用：预分频 64 / 重装 4095，LSI ≈ 32 kHz 时超时约 8.2 s；Bootloader 在轮询、擦除、CRC、搬运及跳转前喂狗。IWDG 启动后无法关闭，跳转到 APP 后仍持续运行，APP 必须自行周期性喂狗 |
| 调试打印 | SEGGER RTT（`App/RTT/`），`LOG.h` 提供 `log_i / log_w / log_e / log_a` |
| 工程生成 | STM32CubeMX（[flashloader_stm32f446re.ioc](flashloader_stm32f446re.ioc)），CMake + arm-none-eabi-gcc |

## 3. 存储器布局

布局参数集中在 [config.h](Flashloader/config.h)，并由 `FL_STATIC_ASSERT` 在编译期自检：

| 区域 | 起始地址 | 大小 | 对应宏 |
| --- | --- | --- | --- |
| Flashloader | `0x0800_0000` | 48 KB（3 × 16 KB 扇区） | `MCU_FLASHLOADER_START_ADDRESS` / `MCU_FLASHLOADER_SIZE` |
| InfoPage | `0x0800_C000` | 16 KB（1 个扇区） | `MCU_INFO_PAGE_START_ADDRESS` / `MCU_INFO_PAGE_SIZE` |
| APP_A | `0x0801_0000` | 448 KB（`0x70000`） | `MCU_APP_START_ADDRESS` / `MCU_APP_SIZE` |
| 暂存区（APP_B） | 外部 Flash `0x0000_0000` | 32 KB（`0x8000`） | `MCU_BUFFER_START_ADDRESS` / `MCU_BUFFER_SIZE`，区域 `FL_REGION_EXT` |

外部 Flash（GD25Q16E，2 MB）通过 `FL_USE_EXT_FLASH = 1` 启用，仅作为升级包暂存区，不可执行（不能设置 VTOR 或跳转）。APP_A 始终位于内部 Flash。

注意事项：

- **InfoPage 当前为单页配置**（`FL_INFO_PAGE_COUNT = 1`）：第二个 16 KB 扇区正是 `APP_A` 起始地址，因此不能直接改为 2 页；若需双页掉电轮转，需将 `APP_A` 后移到 `0x0801_4000` 并重新核算 `MCU_APP_SIZE`。`fl_info.c` 本身已支持任意页数的轮转与序号择优。
- **暂存区容量即单次下载上限**：`MCU_BUFFER_SIZE` 当前为 32 KB（外部 Flash 中划出），超过该长度的固件会在写入暂存区时失败；需要更大镜像时调大 `MCU_BUFFER_SIZE`（外部 Flash 总容量 2 MB）。
- 编译期断言会检查各区域地址/大小关系；内部 Flash 范围检查基于 `MCU_FLASH_SIZE = 0x00080000`（512 KB）。
- 链接脚本 [STM32F446xx_FLASH.ld](STM32F446xx_FLASH.ld) 仍按整片 512 KB Flash / 128 KB RAM 描述 Bootloader 自身，不会限制到 48 KB 分区；当前固件实际占用约 41 KB，修改代码后需确认不超过 48 KB，否则会覆盖 InfoPage。APP 工程需按其起始地址（`0x0801_0000`）单独调整链接脚本。

## 4. 软件架构

```
Flashloader/
├── fl_type.h                 统一返回码（FL_OK / FL_E*）与通用宏
├── config.h                  型号、版本、分区、缓冲、YModem 参数 + 编译期断言
├── fl_port.h/.c              移植层：HAL 时基、USART 收发、看门狗、跳转、Flash 驱动绑定
├── fl_flash.c/.h             区域抽象（内部 Flash / 外部 Flash）+ 范围与擦除单位处理
├── fl_info.c/.h              InfoPage 记录：页轮转、CRC、序号择优、回读校验
├── fl_staging.c/.h           暂存区写入器：按页擦除 + 增量 CRC32
├── fl_crc.c/.h               CRC-16/XMODEM 与 CRC-32
├── ymodem.c/.h               YModem 接收端（与 UART、Flash 均解耦）
├── flashloader_protocol.c/.h 串口菜单、状态打印与命令分发
└── app_flashloader.c/.h      启动 / 搬运 / 校验 / 跳转 / 确认 / 恢复出厂

Bsp/
├── bsp_flash.c/.h            内部 Flash 驱动（分扇区擦除、字/字节编程、回读校验）
├── bsp_ext_flash.c/.h        GD25Q16E 外部 Flash 驱动（JEDEC 探测、页编程、扇区/块擦除）
├── bsp_spi.c/.h              SPI2 收发与片选控制
└── bsp_uart.c/.h             USART1 DMA + IDLE 环形缓冲接收与阻塞发送

App/
├── app_main.c/.h             app_init() / app_loop()：启动流程调度
└── RTT/                      SEGGER RTT 调试日志（LOG.h）

Core/                         STM32CubeMX 生成的 HAL 初始化与中断
Docs/                         YModem 协议说明、代码审查记录
host/                         Python + PySide6 上位机（详见 host/README.md）
```

分层关系：

```
main.c ──> app_main ──> flashloader_protocol ──> ymodem ──> fl_staging ──> fl_flash ──> fl_port ──> Bsp
                             └────────────────> app_flashloader ──> fl_info ──> fl_flash
```

设计要点：

- **I/O 注入**：`ym_io_t`（getc/putc/flush）与 `ym_sink_t`（begin/write）都是函数表，协议逻辑与 UART、Flash 解耦。
- **区域抽象**：`fl_flash` 统一封装内部/外部 Flash 的读写擦与范围检查，`fl_port_flash_drv()` 绑定具体驱动（内部 `bsp_flash`、外部 `bsp_ext_flash`）。
- **状态机**：`fl_img_state_t` 描述暂存区/APP 区镜像所处阶段，所有切换都随 InfoPage 一起持久化。

| 状态 | 含义 |
| --- | --- |
| `FL_IMG_EMPTY` | 暂存区无镜像 |
| `FL_IMG_DOWNLOADING` | 正在接收数据 |
| `FL_IMG_READY` | 暂存区镜像完整且 CRC 通过，等待搬运 |
| `FL_IMG_LOADING` | 正在搬运到 APP 区（可掉电续搬） |
| `FL_IMG_VALID` | APP 区镜像有效，可启动 |
| `FL_IMG_INVALID` | APP 区镜像损坏 |

## 5. 启动与升级流程

上电后 `app_init()` 完成 RTT、外部 Flash（`bsp_ef_init()`）、协议层初始化，随后 `app_loop()` 按以下顺序执行：

1. `fl_boot_init()` — 绑定 Flash 驱动并初始化内部 Flash；载入 InfoPage（多页时取序号更新且校验通过者）。若 InfoPage 完全无效，尝试从 APP_A 镜像反推记录（全区域 CRC32，对应 SWD 直接烧写 APP 的场景）；仍失败则进入串口救砖。
2. `fl_boot_update_pending()` — 若状态为 `READY` 或 `LOADING`，说明存在待搬运/未完成的搬运。
3. `fl_boot_apply_update()` — 擦除并搬运暂存区到 APP_A，支持从 `load_progress` 续搬（进度向下对齐到扇区边界后重擦重写）；每 32 KB 持久化一次进度并喂狗；搬运完成后重算 APP 区 CRC32，通过则转 `VALID`，否则转 `INVALID`。
4. `fl_boot_app_callable()` — 校验状态、`boot_tries`、向量表（初始 MSP 在 RAM 范围且 8 字节对齐，复位向量在 APP_A 范围且 Thumb 位为 1）、APP 区 CRC32。
5. 若 APP 可启动：等待 5 秒启动窗口（`press any key to enter bootloader`），期间任意键进入串口菜单；超时未按键则 `fl_boot_jump()`。
6. `fl_boot_jump()` — `boot_tries` 加一并持久化，关闭 UART/中断与 HAL、设置 VTOR，切换到 APP 的 MSP 并从复位向量跳转（不返回）。
7. APP 启动成功后应调用 `fl_boot_confirm()` — 清零 `boot_tries`，确认镜像。连续 `FL_APP_MAX_BOOT_TRIES`（默认 3）次未确认，Bootloader 将不再自动跳转 APP，停在串口菜单。

升级数据流：

```
上位机 --YModem--> USART1 --> ymodem.c --> fl_staging.c --> 外部 Flash 暂存区
                                                   │ CRC32
                                                   ▼
                                          fl_boot_register_image()
                                          （回读暂存区复算 CRC32，写 READY）
                                                   │
                             [3] 安装：fl_boot_apply_update()
                                                   ▼
                                                APP_A --> 跳转
```

## 6. 串口交互

上电后打印版本横幅与菜单（[flashloader_protocol.c](Flashloader/flashloader_protocol.c)），所有命令均已实现：

| 按键 | 功能 | 说明 |
| --- | --- | --- |
| `1` | YModem 下载到暂存区 | 先清空旧暂存登记，再边收边写外部 Flash，显示百分比进度；结束后回读复算 CRC32，输出 `register image: OK/...` |
| `2` | 显示分区 / 镜像信息 | 打印 BL / INFO / APP_A / APP_B 地址范围及暂存区是否外部 Flash |
| `3` | 暂存区安装到 APP_A | 执行或续做搬运，显示进度，成功后提示重启或按 `5` 启动 |
| `4` | 擦除暂存区 | 擦除外部 Flash 暂存区并清除记录中的暂存大小/CRC |
| `5` | 启动 APP_A | 清零 `boot_tries` 并校验可启动后跳转 |
| `6` | 恢复出厂 | 确认 `[y/N]` 后擦除 InfoPage、APP_A 与暂存区 |
| `?` | 重新打印菜单 | |

若存在可启动 APP，上电后先进入 5 秒启动窗口（`press any key to enter bootloader`），期间按键进入菜单，超时自动跳转 APP；无可启动 APP 时直接进入菜单。

YModem 参数（`config.h`）：

| 宏 | 默认值 | 说明 |
| --- | --- | --- |
| `YM_MAX_SIZE` | `MCU_APP_SIZE` | 协议层单次允许的最大镜像（实际仍受 `MCU_BUFFER_SIZE` 暂存区容量限制） |
| `YM_MAX_RETRY` | `10` | 单包最大重试次数 |
| `YM_CHAR_TIMEOUT_MS` | `1000` | 单字节接收超时 |
| `YM_EOT_NAK_FIRST` | `1` | 首个 EOT 回 NAK，兼容 lrzsz |

上位机示例（lrzsz）：

```bash
sb --ymodem firmware.bin -Y    # 或 Tera Term / SecureCRT 的 YModem 发送
```

> 使用通用终端工具时请确保固件大小不超过暂存区容量（默认 32 KB）；推荐使用带长度提示的 [host/README.md](host/README.md) 上位机。

## 7. 构建与烧录

依赖：CMake ≥ 3.22、Ninja、`arm-none-eabi-gcc`（工具链文件 [cmake/gcc-arm-none-eabi.cmake](cmake/gcc-arm-none-eabi.cmake)）。

```powershell
cmake --preset Debug
cmake --build --preset Debug
# 产物：build/Debug/flashloader_stm32f446re.elf 与同名 .map
```

`Flashloader/`、`Bsp/`、`App/` 源码及头文件路径已在顶层 [CMakeLists.txt](CMakeLists.txt) 中接入。当前 Debug 构建占用约 41 KB Flash（需 ≤ 48 KB 分区）与约 10 KB RAM。

链接参数由 [cmake/gcc-arm-none-eabi.cmake](cmake/gcc-arm-none-eabi.cmake) 提供（`-T STM32F446xx_FLASH.ld`、`nano.specs`、`-Map`、`--gc-sections`、`--print-memory-usage`）。当前没有 `.bin` / `.hex` 后置目标，需要时自行追加：

```powershell
arm-none-eabi-objcopy -O ihex build\Debug\flashloader_stm32f446re.elf build\Debug\flashloader_stm32f446re.hex
arm-none-eabi-objcopy -O binary build\Debug\flashloader_stm32f446re.elf build\Debug\flashloader_stm32f446re.bin
```

烧录（ST-LINK + STM32CubeProgrammer）：

```powershell
STM32_Programmer_CLI -c port=SWD -w build\Debug\flashloader_stm32f446re.elf -v -rst
```

约定：

- [cmake/stm32cubemx/CMakeLists.txt](cmake/stm32cubemx/CMakeLists.txt) 由 STM32CubeMX 生成，**不要手改**；用户源码与头文件路径应加在顶层 [CMakeLists.txt](CMakeLists.txt)。
- 外设改动请修改 `.ioc` 后重新生成，避免手改生成代码。
- 只做 out-of-source 构建：源码树内不应出现 `CMakeCache.txt`、`CMakeFiles/`、`cmake_install.cmake`、`Makefile`、`cmake/stm32cubemx/CMakeFiles/`，发现即为历史残留，可直接删除。
- 构建产物不入库：[.gitignore](.gitignore) 已忽略 `build/`、`CMakeFiles/`、`CMakeCache.txt`、`cmake_install.cmake`、`compile_commands.json`、`*.elf`、`*.map`、各类中间文件及 IDE 配置；请勿把生成物重新提交。
- APP 工程需链接到 `MCU_APP_START_ADDRESS`（`0x0801_0000`），重定位向量表，并在启动成功后调用 `fl_boot_confirm()`。

## 8. 上位机

`host/` 目录提供 Python + PySide6 串口上位机（环境搭建与完整说明见 [host/README.md](host/README.md)），支持：

- 串口连接与同步进入 Bootloader（在上电 5 秒启动窗口内发送按键）；
- 选择 `.bin` 固件并发送菜单命令 `1`，使用 1 KB 帧 + CRC-16/XMODEM 完成 YModem 传输，支持重传、取消（`CAN CAN`）与进度显示；
- 可选“下载后自动安装到 APP_A”，以及分区信息 / 安装 / 擦除暂存区 / 启动 APP / 恢复出厂等菜单按钮；
- 选择固件时提示大小/CRC32，超过默认暂存区容量（32 KB）或 APP_A 上限时给出警告。

## 9. 测试

- 固件：`cmake --build --preset Debug` 可正常编译链接；已完成实机串口下载、安装与启动联调。
- 上位机：进入 `host/` 后运行内置单元测试（14 个用例，全部通过）：

```powershell
.\.venv\Scripts\python.exe -m unittest discover -s tests -v
```

## 10. 模块进度

| 模块 | 内容 | 状态 |
| --- | --- | --- |
| `fl_type.h` | 返回码、通用宏 | ✅ 完成 |
| `fl_crc.c/.h` | CRC-16/XMODEM、CRC-32（半字节查表） | ✅ 完成 |
| `fl_flash.c/.h` | 区域驱动绑定、读/写/擦除封装、范围检查 | ✅ 完成 |
| `fl_info.c/.h` | InfoPage 记录、CRC、序号择优、页轮转、回读校验 | ✅ 完成（当前配置为单页） |
| `fl_staging.c/.h` | 按页擦除的流式写入 + 增量 CRC32 | ✅ 完成 |
| `ymodem.c/.h` | YModem 接收端（含 128 B / 1 KB 帧、重传、中止、进度回调） | ✅ 完成 |
| `flashloader_protocol.c/.h` | 串口菜单、状态打印、全部 7 条命令 | ✅ 完成 |
| `app_flashloader.c/.h` | 启动 / 搬运 / 校验 / 跳转 / 确认 / 恢复出厂 | ✅ 完成 |
| 移植层 `fl_port.c` | HAL 时基、USART1 收发、Flash 驱动绑定、跳转、看门狗接口 | ✅ 完成 |
| BSP | 内部 Flash、GD25Q16E 外部 Flash、SPI2、USART DMA 环形缓冲 | ✅ 完成 |
| 构建接入 | `Flashloader/`、`Bsp/`、`App/` 接入 CMake | ✅ 完成 |
| PC 上位机 | PySide6 GUI、YModem 发送端、串口工作线程、单元测试 | ✅ 完成 |
| 看门狗 | IWDG 驱动与配置已保留，当前调试阶段未启用 | ⏸ 预留 |

## 11. 相关文档

- [host/README.md](host/README.md) —— 上位机运行环境、使用步骤与打包说明
- [Docs/YModem.md](Docs/YModem.md) —— YModem 协议详解与本实现逐段说明（帧格式、时序、异常恢复、上位机联调建议）
- [Docs/CodeReview.md](Docs/CodeReview.md) —— 代码审查记录（已修复项已移除，仅保留尚未处理的问题与优化建议）

## 12. 作者

Fariscooool &lt;fariscooool@gmail.com&gt;
