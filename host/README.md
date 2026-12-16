# FlashLoaderHost（Python + PySide6 上位机）

用于 STM32F446RE Flashloader 的串口上位机，完全兼容当前下位机的串口菜单与 YModem 接收协议。

## 运行环境

- 独立虚拟环境位于 `host/.venv`，不依赖主机 Python 第三方库。
- 依赖：`PySide6`、`pyserial`（见 [requirements.txt](./requirements.txt)）。

首次运行或重建环境：

```powershell
cd host
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r requirements.txt
```

启动：
进入host文件夹
```powershell
(Set-ExecutionPolicy -Scope Process -ExecutionPolicy RemoteSigned) ; (& d:\UserDev\WorkingFolder\flashloader\Firmware\flashloader_stm32f446re\host\.venv\Scripts\Activate.ps1)
.\run.bat
# 或
.\.venv\Scripts\python.exe main.py
```

## 使用步骤

1. 选择串口（默认 115200 8N1）并点击“连接串口”。
2. 点击“同步 / 进入 Bootloader”：
   - 若设备没有可启动 APP，上电后直接进入菜单；
   - 若设备会启动 APP，请先复位设备，并在上电后 5 秒的 `press any key to enter bootloader` 窗口内点击该按钮。
3. 选择 `.bin` 固件文件，点击“开始升级”：
   - 自动发送 `1` 进入 YModem 接收模式；
   - 使用 1 KB 帧 + CRC-16/XMODEM 发送固件，支持超时/NAK 重传、EOT 两次握手和结束空帧；
   - 设备回显 `register image: OK` 后，按勾选项自动发送 `3` 安装到 APP_A。
4. 安装完成后点击“启动 APP (5)”。

所有菜单命令等待设备应答的超时时间为 5 秒，超时未收到应答直接判定为失败。

其他按钮对应下位机菜单：

| 按钮 | 命令 | 说明 |
| --- | --- | --- |
| 分区信息 | `2` | 显示分区及地址 |
| 安装暂存区 | `3` | 将暂存区镜像搬运到 APP_A |
| 擦除暂存区 | `4` | 擦除暂存区内容 |
| 启动 APP | `5` | 校验后跳转到 APP_A |
| 恢复出厂 | `6` + `y` | 擦除 InfoPage、APP_A 与暂存区 |
| 刷新菜单 | `?` | 重新打印菜单 |

## 固件限制（与 `Flashloader/config.h` 一致）

- APP_A 最大大小：`MCU_APP_SIZE = 448 KB`（`0x70000`）。
- 默认暂存区：`MCU_BUFFER_SIZE = 32 KB`（外部 Flash）；超过时上位机会提示，若下位机未调整配置，写入暂存区会失败。
- YModem 文件名长度限制为 62 字节 ASCII，上位机会自动截断/替换非法字符。

## 测试

```powershell
.\.venv\Scripts\python.exe -m unittest discover -s tests -v
```

## 后续打包建议

在 `host` 目录安装 PyInstaller 后可直接打包为单文件/目录（无需在仓库中提交 `.venv` 和 `build`）：

```powershell
.\.venv\Scripts\python.exe -m pip install pyinstaller
.\.venv\Scripts\pyinstaller.exe --noconfirm --windowed --name FlashLoaderHost main.py
```

若希望减小体积，可将依赖改为只安装 `PySide6-Essentials`（同样提供 `PySide6` 导入名）。
