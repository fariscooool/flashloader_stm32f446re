"""PySide6 main window for the Flashloader host tool."""

from __future__ import annotations

import time
from pathlib import Path

import serial.tools.list_ports
from PySide6.QtCore import Qt
from PySide6.QtGui import QFont
from PySide6.QtWidgets import (
    QCheckBox,
    QComboBox,
    QFileDialog,
    QGridLayout,
    QGroupBox,
    QHBoxLayout,
    QLabel,
    QLineEdit,
    QMainWindow,
    QMessageBox,
    QProgressBar,
    QPushButton,
    QPlainTextEdit,
    QVBoxLayout,
    QWidget,
)

from .crc import crc32_ieee
from .protocol import DEFAULT_STAGING_SIZE, MCU_APP_SIZE
from .serial_worker import SerialWorker


class MainWindow(QMainWindow):
    def __init__(self) -> None:
        super().__init__()
        self.setWindowTitle("Flashloader STM32F446RE 上位机")
        self.resize(920, 720)

        self._worker = SerialWorker()
        self._connected = False
        self._busy = False
        self._current_op = ""
        self._cancellable = False
        self._firmware_path = ""
        self._firmware_valid = False

        self._build_ui()
        self._connect_signals()
        self._refresh_ports()
        self._update_controls()
        self._worker.start()

    # ── UI construction ─────────────────────────────────────────────────

    def _build_ui(self) -> None:
        central = QWidget(self)
        root = QVBoxLayout(central)
        self.setCentralWidget(central)

        # Connection group
        conn_group = QGroupBox("串口连接")
        conn_layout = QGridLayout(conn_group)

        self.port_combo = QComboBox()
        self.port_combo.setMinimumWidth(260)
        self.refresh_button = QPushButton("刷新串口")
        self.baud_combo = QComboBox()
        self.baud_combo.setEditable(True)
        self.baud_combo.addItems(["115200", "230400", "460800", "921600", "57600", "38400", "9600"])
        self.baud_combo.setCurrentText("115200")
        self.connect_button = QPushButton("连接串口")

        conn_layout.addWidget(QLabel("端口:"), 0, 0)
        conn_layout.addWidget(self.port_combo, 0, 1)
        conn_layout.addWidget(self.refresh_button, 0, 2)
        conn_layout.addWidget(QLabel("波特率:"), 0, 3)
        conn_layout.addWidget(self.baud_combo, 0, 4)
        conn_layout.addWidget(self.connect_button, 0, 5)
        conn_layout.setColumnStretch(1, 1)
        root.addWidget(conn_group)

        # Firmware group
        file_group = QGroupBox("固件升级")
        file_layout = QGridLayout(file_group)

        self.file_edit = QLineEdit()
        self.file_edit.setPlaceholderText("选择要升级的 APP 固件 (.bin)")
        self.file_edit.setReadOnly(True)
        self.browse_button = QPushButton("选择固件...")
        self.auto_install_check = QCheckBox("下载后自动安装到 APP_A")
        self.auto_install_check.setChecked(True)
        self.upgrade_button = QPushButton("开始升级")
        self.upgrade_button.setMinimumHeight(34)

        self.file_info_label = QLabel("未选择固件")
        self.file_info_label.setWordWrap(True)

        file_layout.addWidget(QLabel("固件文件:"), 0, 0)
        file_layout.addWidget(self.file_edit, 0, 1)
        file_layout.addWidget(self.browse_button, 0, 2)
        file_layout.addWidget(self.file_info_label, 1, 0, 1, 3)
        file_layout.addWidget(self.auto_install_check, 2, 0)
        file_layout.addWidget(self.upgrade_button, 2, 2)
        file_layout.setColumnStretch(1, 1)
        root.addWidget(file_group)

        # Bootloader commands group
        cmd_group = QGroupBox("Bootloader 命令")
        cmd_layout = QHBoxLayout(cmd_group)
        self.sync_button = QPushButton("同步 / 进入 Bootloader")
        self.menu_button = QPushButton("刷新菜单 (?)")
        self.info_button = QPushButton("分区信息 (2)")
        self.install_button = QPushButton("安装暂存区 (3)")
        self.erase_button = QPushButton("擦除暂存区 (4)")
        self.boot_button = QPushButton("启动 APP (5)")
        self.factory_button = QPushButton("恢复出厂 (6)")

        for button in (
            self.sync_button,
            self.menu_button,
            self.info_button,
            self.install_button,
            self.erase_button,
            self.boot_button,
            self.factory_button,
        ):
            cmd_layout.addWidget(button)
        root.addWidget(cmd_group)

        # Progress group
        progress_group = QGroupBox("进度")
        progress_layout = QGridLayout(progress_group)
        self.progress_bar = QProgressBar()
        self.progress_bar.setRange(0, 100)
        self.progress_bar.setValue(0)
        self.phase_label = QLabel("空闲")
        self.cancel_button = QPushButton("取消下载")
        self.cancel_button.setEnabled(False)

        progress_layout.addWidget(self.progress_bar, 0, 0)
        progress_layout.addWidget(self.cancel_button, 0, 1)
        progress_layout.addWidget(self.phase_label, 1, 0, 1, 2)
        progress_layout.setColumnStretch(0, 1)
        root.addWidget(progress_group)

        # Log
        log_group = QGroupBox("串口日志")
        log_layout = QVBoxLayout(log_group)
        self.log_edit = QPlainTextEdit()
        self.log_edit.setReadOnly(True)
        self.log_edit.setMaximumBlockCount(5000)
        self.log_edit.setFont(QFont("Consolas", 9))
        self.clear_log_button = QPushButton("清空日志")
        log_layout.addWidget(self.log_edit)
        log_layout.addWidget(self.clear_log_button, alignment=Qt.AlignmentFlag.AlignRight)
        root.addWidget(log_group, 1)

        self.statusBar().showMessage("就绪")

    def _connect_signals(self) -> None:
        self.refresh_button.clicked.connect(self._refresh_ports)
        self.connect_button.clicked.connect(self._toggle_connection)
        self.browse_button.clicked.connect(self._browse_firmware)
        self.upgrade_button.clicked.connect(self._start_upgrade)
        self.sync_button.clicked.connect(lambda: self._start_op("sync", phase="正在同步 Bootloader ..."))
        self.menu_button.clicked.connect(lambda: self._start_op("menu", phase="请求菜单 ..."))
        self.info_button.clicked.connect(lambda: self._start_op("info", phase="读取分区信息 ..."))
        self.install_button.clicked.connect(lambda: self._start_op("install", phase="安装暂存区 ..."))
        self.erase_button.clicked.connect(lambda: self._start_op("erase_staging", phase="擦除暂存区 ..."))
        self.boot_button.clicked.connect(lambda: self._start_op("boot_app", phase="启动 APP ..."))
        self.factory_button.clicked.connect(self._confirm_factory_reset)
        self.cancel_button.clicked.connect(self._cancel_download)
        self.clear_log_button.clicked.connect(self.log_edit.clear)

        self._worker.line_received.connect(self._append_device_line)
        self._worker.host_log.connect(self._append_host_line)
        self._worker.progress_changed.connect(self._on_progress)
        self._worker.phase_changed.connect(self.phase_label.setText)
        self._worker.connected_changed.connect(self._on_connected_changed)
        self._worker.operation_finished.connect(self._on_operation_finished)

    # ── UI helpers ──────────────────────────────────────────────────────

    def _refresh_ports(self) -> None:
        self.port_combo.clear()
        ports = sorted(serial.tools.list_ports.comports(), key=lambda p: p.device)
        for port in ports:
            description = port.description or ""
            if description and description != port.device:
                self.port_combo.addItem(f"{port.device} - {description}", port.device)
            else:
                self.port_combo.addItem(port.device, port.device)
        if not ports:
            self.port_combo.addItem("未发现串口", "")

    def _update_controls(self) -> None:
        idle = not self._busy
        self.port_combo.setEnabled(idle and not self._connected)
        self.baud_combo.setEnabled(idle and not self._connected)
        self.refresh_button.setEnabled(idle and not self._connected)
        self.connect_button.setEnabled(idle)
        self.connect_button.setText("断开连接" if self._connected else "连接串口")

        self.browse_button.setEnabled(idle)
        self.auto_install_check.setEnabled(idle)
        self.upgrade_button.setEnabled(idle and self._connected and self._firmware_valid)

        for button in (
            self.sync_button,
            self.menu_button,
            self.info_button,
            self.install_button,
            self.erase_button,
            self.boot_button,
            self.factory_button,
        ):
            button.setEnabled(idle and self._connected)

        self.cancel_button.setEnabled(self._busy and self._cancellable)

    def _append_device_line(self, line: str) -> None:
        self.log_edit.appendPlainText(line)

    def _append_host_line(self, line: str) -> None:
        self.log_edit.appendPlainText(line)

    def _log_host(self, text: str) -> None:
        stamp = time.strftime("%H:%M:%S")
        self._append_host_line(f"[{stamp}] {text}")

    # ── actions ─────────────────────────────────────────────────────────

    def _toggle_connection(self) -> None:
        if self._busy:
            return
        if self._connected:
            self._busy = True
            self._current_op = "disconnect"
            self._cancellable = False
            self.phase_label.setText("正在断开串口 ...")
            self._update_controls()
            self._worker.enqueue("disconnect")
            return

        port = self.port_combo.currentData()
        if not port:
            QMessageBox.warning(self, "串口", "请选择串口")
            return
        try:
            baud = int(self.baud_combo.currentText().strip())
            if baud <= 0:
                raise ValueError
        except ValueError:
            QMessageBox.warning(self, "串口", "波特率无效")
            return

        self._busy = True
        self._current_op = "connect"
        self._cancellable = False
        self.phase_label.setText("正在连接串口 ...")
        self._update_controls()
        self._worker.enqueue("connect", port, baud)

    def _browse_firmware(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self,
            "选择固件镜像",
            "",
            "固件镜像 (*.bin);;所有文件 (*.*)",
        )
        if path:
            self._set_firmware(path)

    def _set_firmware(self, path: str) -> None:
        self._firmware_path = path
        self.file_edit.setText(path)
        self._update_file_info()
        self._update_controls()

    def _update_file_info(self) -> None:
        path = self._firmware_path
        if not path:
            self._firmware_valid = False
            self.file_info_label.setText("未选择固件")
            self.file_info_label.setStyleSheet("")
            return

        try:
            size = Path(path).stat().st_size
        except OSError as exc:
            self._firmware_valid = False
            self.file_info_label.setText(f"无法读取文件: {exc}")
            self.file_info_label.setStyleSheet("color: #b00020;")
            return

        if size == 0:
            self._firmware_valid = False
            self.file_info_label.setText("文件为空")
            self.file_info_label.setStyleSheet("color: #b00020;")
            return

        if size > MCU_APP_SIZE:
            self._firmware_valid = False
            self.file_info_label.setText(
                f"大小: {size} B — 超过 APP_A 分区上限 {MCU_APP_SIZE} B ({MCU_APP_SIZE // 1024} KB)"
            )
            self.file_info_label.setStyleSheet("color: #b00020;")
            return

        try:
            data = Path(path).read_bytes()
            crc_text = f"0x{crc32_ieee(data):08X}"
        except OSError:
            crc_text = "读取失败"

        self._firmware_valid = True
        text = f"大小: {size} B ({size / 1024:.1f} KB)    CRC32: {crc_text}"
        if size > DEFAULT_STAGING_SIZE:
            text += (
                f"\n提示: 超过默认暂存区 {DEFAULT_STAGING_SIZE // 1024} KB "
                "(外部 Flash)；若固件未调整 MCU_BUFFER_SIZE 将写入失败"
            )
            self.file_info_label.setStyleSheet("color: #a05000;")
        else:
            self.file_info_label.setStyleSheet("")

        self.file_info_label.setText(text)

    def _start_op(self, name: str, *args, phase: str = "", cancellable: bool = False) -> None:
        if self._busy or not self._connected:
            return
        self._busy = True
        self._current_op = name
        self._cancellable = cancellable
        if phase:
            self.phase_label.setText(phase)
        if name in ("download", "install"):
            self.progress_bar.setValue(0)
        self._update_controls()
        self._worker.enqueue(name, *args)

    def _start_upgrade(self) -> None:
        if not self._firmware_path or not self._firmware_valid:
            QMessageBox.warning(self, "固件", "请先选择有效的固件文件")
            return
        auto_install = self.auto_install_check.isChecked()
        self._log_host(
            f"[升级] 开始下载 {self._firmware_path}（自动安装: {'是' if auto_install else '否'}）"
        )
        self._start_op(
            "download",
            self._firmware_path,
            auto_install,
            phase="准备下载固件 ...",
            cancellable=True,
        )

    def _confirm_factory_reset(self) -> None:
        if self._busy or not self._connected:
            return
        answer = QMessageBox.question(
            self,
            "恢复出厂",
            "将擦除 InfoPage、APP_A 和暂存区，确定继续吗？",
            QMessageBox.StandardButton.Yes | QMessageBox.StandardButton.No,
            QMessageBox.StandardButton.No,
        )
        if answer == QMessageBox.StandardButton.Yes:
            self._start_op("factory_reset", phase="恢复出厂 ...")

    def _cancel_download(self) -> None:
        if not (self._busy and self._cancellable):
            return
        self.cancel_button.setEnabled(False)
        self.phase_label.setText("正在取消下载 ...")
        self._worker.cancel_current()

    # ── worker signal handlers ──────────────────────────────────────────

    def _on_progress(self, percent: int) -> None:
        self.progress_bar.setValue(max(0, min(100, percent)))

    def _on_connected_changed(self, connected: bool, message: str) -> None:
        self._connected = connected
        if not connected:
            self.phase_label.setText(message)
        self._update_controls()

    def _on_operation_finished(self, name: str, ok: bool, message: str) -> None:
        self._busy = False
        self._current_op = ""
        self._cancellable = False
        prefix = "成功" if ok else "失败"
        self._log_host(f"[{prefix}] {message}")
        self.statusBar().showMessage(message, 10000)
        if ok:
            self.phase_label.setText(message)
        else:
            if name == "download" and message == "下载已取消":
                self.phase_label.setText(message)
            else:
                self.phase_label.setText(f"失败: {message}")
        self._update_controls()

    def closeEvent(self, event) -> None:  # noqa: N802 - Qt API
        self._worker.shutdown()
        if not self._worker.wait(5000):
            self._worker.terminate()
            self._worker.wait(1000)
        event.accept()
