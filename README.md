# flashloader_stm32f446re

STM32F446RET6 Flashloader —— 通过串口 YModem 接收固件、写入暂存区、校验后再搬运到 APP 区的 Bootloader。

> **当前状态：开发中。**
> 协议层与存储层（YModem 接收、Flash 抽象、InfoPage 双页记录、暂存区流式写入、CRC）已具备实现；
> 启动/搬运逻辑（[app_flashloader.c](Flashloader/app_flashloader.c)）、串口移植层、串口菜单剩余命令和构建接入尚未完成。
> 详细进度见 [模块进度](#8-模块进度) 与 [待办与已知缺陷](#9-待办与已知缺陷)。

## 1. 功能概述

| 能力 | 说明 |
| --- | --- |
| 串口菜单 | 通过 USART1 交互，选择下载 / 安装 / 启动 / 恢复出厂等操作 |
| YModem 下载 | 接收 128 B / 1 KB 数据帧，CRC-16/XMODEM 校验，支持超时重传、重复帧应答、`CAN CAN` 中止 |
| 流式落盘 | 接收过程中按擦除单位边收边写暂存区，不需要在 RAM 中缓存整个镜像 |
| 镜像校验 | 接收同时累计 CRC-32（IEEE 802.3），结束后可回读复算 |
| 掉电安全元数据 | InfoPage 双页轮转 + 记录自带 CRC32 + 递增序号，任意时刻断电至少保留一份完整记录 |
| 断点续搬 | 记录 `load_progress`，搬运中途掉电可从断点继续，不破坏还能启动的旧 APP |
| 启动守卫 | `boot_tries` 计数 + 向量表/CRC 检查，APP 连续启动失败可退回串口升级 |
| 外部 Flash 预留 | 分区表与驱动抽象支持外部存储作为暂存区（SPI2 + DMA 已配置，当前未启用） |

## 2. 硬件平台

| 项 | 配置 |
| --- | --- |
| MCU | STM32F446RET6（Cortex-M4F，512 KB Flash，128 KB SRAM，LQFP64） |
| 时钟 | HSE 8 MHz，PLL：M=4 / N=160 / P=2，SYSCLK 160 MHz，APB1/APB2 = 40 MHz |
| 调试串口 | USART1：PA9 (TX) / PA10 (RX)，115200 8N1，异步，已配置 DMA2_Stream2 接收 |
| 外部 Flash 接口 | SPI2 主机：PB13 (SCK) / PB14 (MISO) / PB15 (MOSI)，DMA1_Stream3/4（暂未接入驱动） |
| 时基 | TIM6 基础定时器（当前 80 MHz / (8+1) / 10000 ≈ 1.125 ms/次），拟作为 `fl_port_tick_ms()` 的毫秒节拍 |
| 工程生成 | STM32CubeMX（[flashloader_stm32f446re.ioc](flashloader_stm32f446re.ioc)），CMake + arm-none-eabi-gcc |

## 3. 存储器布局

布局参数集中在 [config.h](Flashloader/config.h)，并由 `FL_STATIC_ASSERT` 在编译期自检：

| 区域 | 起始地址 | 大小 | 对应宏 |
| --- | --- | --- | --- |
| Flashloader | `0x0800_0000` | 32 KB（2 × 16 KB 扇区） | `MCU_FLASHLOADER_START_ADDRESS` / `MCU_FLASHLOADER_SIZE` |
| InfoPage | `0x0800_8000` | 预留 16 KB（双页方案需 32 KB） | `MCU_INFO_PAGE_START_ADDRESS` / `MCU_INFO_PAGE_SIZE` |
| APP_A | `0x0800_C000` | 剩余空间（按 512 KB 算应为 464 KB） | `MCU_APP_START_ADDRESS` / `MCU_APP_SIZE` |
| 暂存区（APP_B） | **待定** | **待定** | `MCU_BUFFER_START_ADDRESS` / `MCU_BUFFER_SIZE` |

注意事项：

- `MCU_FLASH_SIZE` 目前沿用模板默认值 `0x00800000`（8 MB），与 F446RE 实际的 512 KB 不符，需改为 `0x00080000`；否则地址范围检查会放过越界访问。
- **InfoPage 区大小与双页数量不匹配**：`FL_INFO_PAGE_COUNT = 2` 时第二页地址为 `0x0800_C000`，正是 `APP_A` 起始地址，会覆盖 APP 前 64 字节。二选一：把 InfoPage 区扩为 2 个扇区（`APP_A` 后移到 `0x0801_0000`，`MCU_APP_SIZE` 相应减 16 KB），或改为单页方案（配合写前备份到 RAM 校验）。
- 暂存区尚未分配。可选方案：外挂 SPI Flash（置 `FL_USE_EXT_FLASH=1`，填充 `MCU_BUFFER_*` 与 `MCU_BUFFER_REGION`），或划出内部部分扇区（需重新核算 `MCU_APP_SIZE` 并让 APP 链接脚本避开）。
- 链接脚本 [STM32F446xx_FLASH.ld](STM32F446xx_FLASH.ld) 当前仍按整片 512 KB Flash / 128 KB RAM 描述 Bootloader 自身，APP 工程需按其起始地址（`0x0800_C000`）单独调整。

## 4. 软件架构

```
Flashloader/
├── fl_type.h                 统一返回码（FL_OK / FL_E*）与通用宏
├── config.h                  型号、版本、分区、缓冲、YModem 参数 + 编译期断言
├── fl_port.h                 移植层接口（唯一与 MCU 相关的一层）
├── fl_flash.c/.h             区域抽象（内部 Flash / 外部 Flash）+ 范围与擦除单位处理
├── fl_info.c/.h              InfoPage 记录：双页轮转、CRC、序号择优
├── fl_staging.c/.h           暂存区写入器：按页擦除 + 增量 CRC32
├── fl_crc.c/.h               CRC-16/XMODEM 与 CRC-32
├── ymodem.c/.h               YModem 接收端（与 UART、Flash 均解耦）
├── flashloader_protocol.c/.h 串口菜单与命令分发
└── app_flashloader.c/.h      启动 / 搬运 / 校验 / 跳转（对外 API 已定义，实现待补）
```

> 移植层实现建议放在 `port/fl_port_template.c`，PC 单元测试用 `test/fl_port_host.c` 提供桩实现（见 [fl_port.h](Flashloader/fl_port.h) 注释）；这两个目录尚未创建。

分层关系：

```
main.c ──> flashloader_protocol ──> ymodem ──> fl_staging ──> fl_flash ──> fl_port
                     └──────────> app_flashloader ──> fl_info ──> fl_flash
```

设计要点：

- **I/O 注入**：`ym_io_t`（getc/putc/flush）与 `ym_sink_t`（begin/write）都是函数表，协议逻辑可在 PC 上单元测试。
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

`app_flashloader.h` 定义的上电流程（**API 已定稿，实现待补**）：

1. `fl_boot_init()` — 绑定 Flash 驱动、载入 InfoPage（两页取序号更新且校验通过者）；InfoPage 完全无效时尝试从 APP 区镜像重建记录（对应 SWD 直接烧写 APP 的场景）。
2. `fl_boot_update_pending()` — 判断是否需要把暂存区搬到 APP 区（`READY` 或 `LOADING`）。
3. `fl_boot_apply_update()` — 执行/续做搬运，成功后状态转 `VALID`。
4. `fl_boot_app_callable()` — 校验状态、向量表、CRC32 是否全部通过。
5. `fl_boot_jump()` — `boot_tries` 加一并持久化，设置 MSP/VTOR 后跳转到 APP 复位向量（不返回）。
6. APP 启动成功后调用 `fl_boot_confirm()` — 清零 `boot_tries`，确认镜像。

升级数据流：

```
上位机 --YModem--> USART1 --> ymodem.c --> fl_staging.c --> 暂存区
                                                   │ CRC32
                                                   ▼
                                          fl_boot_register_image()
                                                   │
                             [3] 安装：fl_boot_apply_update()
                                                   ▼
                                                APP_A --> 跳转
```

## 6. 串口交互

上电后打印版本横幅与菜单（[flashloader_protocol.c](Flashloader/flashloader_protocol.c)）：

| 按键 | 功能 | 状态 |
| --- | --- | --- |
| `1` | YModem 下载到暂存区 | 已实现 `cmd_download()`；注册镜像依赖的 `fl_boot_register_image()` 尚未实现 |
| `2` | 显示分区 / 镜像信息 | 未实现 |
| `3` | 暂存区安装到 APP_A | 未实现 |
| `4` | 擦除暂存区 | 未实现 |
| `5` | 启动 APP_A | 未实现 |
| `6` | 恢复出厂（擦 InfoPage + 暂存区） | 未实现 |
| `?` | 重新打印菜单 | 未实现 |

YModem 参数（`config.h`）：

| 宏 | 默认值 | 说明 |
| --- | --- | --- |
| `YM_MAX_SIZE` | `MCU_APP_SIZE` | 单次允许下载的最大镜像 |
| `YM_MAX_RETRY` | `10` | 单包最大重试次数 |
| `YM_CHAR_TIMEOUT_MS` | `1000` | 单字节接收超时 |
| `YM_EOT_NAK_FIRST` | `1` | 首个 EOT 回 NAK，兼容 lrzsz |

上位机示例（lrzsz）：

```bash
sb --ymodem firmware.bin -Y    # 或 Tera Term / SecureCRT 的 YModem 发送
```

## 7. 构建与烧录

依赖：CMake ≥ 3.22、Ninja、`arm-none-eabi-gcc`（工具链文件 [cmake/gcc-arm-none-eabi.cmake](cmake/gcc-arm-none-eabi.cmake)）。

```powershell
cmake --preset Debug
cmake --build --preset Debug
# 产物：build/Debug/flashloader_stm32f446re.elf 与同名 .map
```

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

## 8. 模块进度

| 模块 | 内容 | 状态 |
| --- | --- | --- |
| `fl_type.h` | 返回码、通用宏 | ✅ 完成 |
| `fl_crc.c/.h` | CRC-16/XMODEM、CRC-32（半字节查表） | ✅ 完成 |
| `fl_flash.c/.h` | 区域驱动绑定、读/写/擦除封装、范围检查 | ⚠️ 已实现，存在缺陷（见 §9） |
| `fl_info.c/.h` | InfoPage 双页记录、CRC、序号择优、回读校验 | ⚠️ 已实现，双页读取与分区预留有缺陷（见 §9） |
| `fl_staging.c/.h` | 按页擦除的流式写入 + 增量 CRC32 | ✅ 完成 |
| `ymodem.c/.h` | YModem 接收端（含 128 B / 1 KB 帧、重传、中止、进度回调） | ✅ 完成 |
| `flashloader_protocol.c/.h` | 菜单打印、状态打印、下载命令 | 🚧 仅命令 `1`；依赖的 `fl_boot_register_image()` 未实现 |
| `app_flashloader.c/.h` | 启动 / 搬运 / 校验 / 跳转 / 确认 / 恢复出厂 | 🚧 仅头文件声明，`.c` 为空 |
| 命名规范 | `bl_*` → `fl_*` 前缀统一（代码、注释、文档） | ✅ 已完成 |
| 移植层（`fl_port.h` 实现） | USART1 收发、ms 节拍、内部 Flash 驱动、跳转与复位 | ❌ 未实现 |
| `App/` | 示例/用户应用工程 | ❌ 预留空目录 |
| 构建接入 | 将 `Flashloader/` 源码与 include 路径加入 CMake | ❌ 未接入 |

## 9. 待办与已知缺陷

已知缺陷（接入构建与联调前需要修复）：

| 文件 | 问题 |
| --- | --- |
| [config.h](Flashloader/config.h) | `MCU_BUFFER_SIZE` / `MCU_BUFFER_END_ADDRESS` 为空宏；`MCU_FLASH_SIZE` 默认 8 MB 需改为 512 KB |
| [config.h](Flashloader/config.h) + [fl_info.c](Flashloader/fl_info.c) | 双页 InfoPage 与预留空间冲突：第 2 页落在 `APP_A` 起始地址，见 §3 |
| [fl_flash.c](Flashloader/fl_flash.c) | `fl_flash_init()` / `fl_flash_erase()` 声明为 `void` 却 `return` 状态值；`fl_flash_erase()` 末尾缺少返回值；`fl_flash_range_ok()` 存在空指针解引用且边界判断误用 `&&`；`len == NULL` 的写法错误 |
| [fl_info.c](Flashloader/fl_info.c) | `page_read()` 忽略 `index`，两页都读 page 0，双页轮转实际不生效 |
| 全工程 | `fl_port_*` 全部未实现，链接会失败 |

功能待办：

- [ ] 实现 `fl_port_*` 移植层：USART1 轮询收发（或 DMA）、TIM6 毫秒节拍、内部 Flash 读写擦（含等待/错误处理）、`fl_port_jump_to_app()`、`fl_port_system_reset()`
- [ ] 决定并实现暂存区（外部 SPI Flash 驱动或内部扇区）
- [ ] 实现 [app_flashloader.c](Flashloader/app_flashloader.c) 中全部接口
- [ ] 补全串口菜单命令 2~6 与主循环分发（含看门狗喂狗挂点，代码中 `ADD_DRIVER_HERE` 标记处）
- [ ] 下载开始前接入 `fl_boot_begin_download()`（[flashloader_protocol.c](Flashloader/flashloader_protocol.c) 中当前被注释），避免用旧的 CRC 登记被覆盖了一半的暂存镜像
- [ ] 在顶层 CMake 中加入 `Flashloader/` 源码与 `include_directories`
- [ ] 上位机联调：正常下载、CRC 错误、长度不符、主动中止、下载中掉电、搬运中掉电
- [ ] 提供示例 APP 工程（链接到 `MCU_APP_START_ADDRESS`，启动后调用 `fl_boot_confirm()`）

## 10. 相关文档

- [Docs/YModem.md](Docs/YModem.md) —— YModem 协议详解与本实现逐段说明（帧格式、时序、异常恢复、上位机联调建议）

## 11. 作者

Fariscooool &lt;fariscooool@gmail.com&gt;
