"""Background serial worker: text protocol, firmware commands and YModem upgrade."""

from __future__ import annotations

import queue
import re
import threading
import time
from pathlib import Path

import serial
from PySide6.QtCore import QThread, Signal

from .protocol import (
    BOOT_APP_FAIL_MARKERS,
    BOOT_APP_MARKER,
    BOOT_WINDOW_MARKER,
    CMD_BOOT_APP,
    CMD_DOWNLOAD,
    CMD_ERASE_STAGING,
    CMD_FACTORY_RESET,
    CMD_INFO,
    CMD_INSTALL,
    CMD_MENU,
    DEFAULT_STAGING_SIZE,
    DOWNLOAD_STATUS_MARKER,
    ERASE_STAGING_MARKER,
    FACTORY_PROMPT_MARKER,
    FACTORY_RESULT_MARKER,
    INFO_END_MARKER,
    INSTALL_MARKER,
    MCU_APP_SIZE,
    REGISTER_MARKER,
    WAIT_YMODEM_MARKER,
    is_menu_marker,
    is_status_ok,
    status_after,
)
from .ymodem import YModemCancelled, YModemError, YModemSender, sanitize_filename


_PROGRESS_RE = re.compile(r"^\s*progress\s+(\d+)%\s*$")
COMMAND_RESPONSE_TIMEOUT = 5.0


class TextAssembler:
    """Splits firmware UART text on CR/LF and recognises progress lines."""

    def __init__(self) -> None:
        self._buf = ""

    def reset(self) -> None:
        self._buf = ""

    def feed(self, chunk: bytes) -> list[tuple[str, str]]:
        text = chunk.decode("ascii", errors="replace")
        events: list[tuple[str, str]] = []
        for ch in text:
            if ch in "\r\n":
                if self._buf:
                    events.append(self._finish_segment())
            else:
                self._buf += ch
                if len(self._buf) > 4096:
                    events.append(self._finish_segment())
        return events

    def _finish_segment(self) -> tuple[str, str]:
        segment = self._buf
        self._buf = ""
        match = _PROGRESS_RE.match(segment)
        if match:
            return ("progress", match.group(1))
        return ("line", segment.rstrip())


class _WorkerLink:
    def __init__(self, worker: "SerialWorker") -> None:
        self._worker = worker

    def read_byte(self, timeout: float) -> int | None:
        return self._worker._read_byte_raw(timeout)

    def write(self, data: bytes) -> None:
        self._worker._write_bytes(data)


class SerialWorker(QThread):
    line_received = Signal(str)
    host_log = Signal(str)
    progress_changed = Signal(int)
    phase_changed = Signal(str)
    connected_changed = Signal(bool, str)
    operation_finished = Signal(str, bool, str)

    def __init__(self) -> None:
        super().__init__()
        self._commands: queue.Queue[tuple[str, tuple]] = queue.Queue()
        self._stop = threading.Event()
        self._cancel = threading.Event()
        self._ser: serial.Serial | None = None
        self._assembler = TextAssembler()

    # ── public API (called from the UI thread) ──────────────────────────

    def enqueue(self, name: str, *args) -> None:
        self._commands.put((name, args))

    def cancel_current(self) -> None:
        self._cancel.set()

    def shutdown(self) -> None:
        self._stop.set()
        self._cancel.set()
        self._commands.put(("noop", ()))

    # ── QThread entry point ─────────────────────────────────────────────

    def run(self) -> None:
        try:
            while not self._stop.is_set():
                try:
                    name, args = self._commands.get(timeout=0.02)
                except queue.Empty:
                    name, args = "", ()
                if name and name != "noop":
                    self._dispatch(name, args)
                if self._stop.is_set():
                    break
                self._idle_pump()
        finally:
            self._close_serial(silent=True)

    # ── command dispatch ────────────────────────────────────────────────

    def _dispatch(self, name: str, args: tuple) -> None:
        if name == "connect":
            self._op_connect(*args)
            return
        if name == "disconnect":
            self._close_serial(silent=False)
            self.connected_changed.emit(False, "已断开串口")
            self.operation_finished.emit("disconnect", True, "已断开串口")
            return

        self._cancel.clear()
        try:
            if self._ser is None:
                raise RuntimeError("串口未连接")
            if name == "sync":
                ok, msg = self._op_sync()
            elif name == "menu":
                ok, msg = self._op_menu()
            elif name == "info":
                ok, msg = self._op_info()
            elif name == "download":
                ok, msg = self._op_download(*args)
            elif name == "install":
                ok, msg = self._op_install()
            elif name == "erase_staging":
                ok, msg = self._op_erase_staging()
            elif name == "factory_reset":
                ok, msg = self._op_factory_reset()
            elif name == "boot_app":
                ok, msg = self._op_boot_app()
            else:
                ok, msg = False, f"未知操作: {name}"
        except serial.SerialException as exc:
            self._close_serial(silent=True)
            self.connected_changed.emit(False, f"串口异常: {exc}")
            ok, msg = False, f"串口异常: {exc}"
        except Exception as exc:  # keep the worker alive on unexpected errors
            ok, msg = False, f"{type(exc).__name__}: {exc}"

        self.operation_finished.emit(name, ok, msg)

    # ── serial helpers ──────────────────────────────────────────────────

    def _op_connect(self, port: str, baud: int) -> None:
        self._close_serial(silent=True)
        try:
            ser = serial.Serial(
                port=port,
                baudrate=baud,
                bytesize=serial.EIGHTBITS,
                parity=serial.PARITY_NONE,
                stopbits=serial.STOPBITS_ONE,
                timeout=0,
                write_timeout=2,
                xonxoff=False,
                rtscts=False,
                dsrdtr=False,
            )
        except Exception as exc:
            msg = f"打开串口失败: {exc}"
            self.connected_changed.emit(False, msg)
            self.operation_finished.emit("connect", False, msg)
            return

        self._ser = ser
        self._assembler.reset()
        try:
            ser.reset_input_buffer()
            ser.reset_output_buffer()
        except Exception:
            pass
        msg = f"已连接 {port} @ {baud}"
        self.connected_changed.emit(True, msg)
        self.host_log.emit(f"[连接] {msg}")
        self.operation_finished.emit("connect", True, msg)

    def _close_serial(self, *, silent: bool) -> None:
        ser = self._ser
        self._ser = None
        if ser is not None:
            try:
                ser.close()
            except Exception:
                pass
        self._assembler.reset()
        if not silent:
            self.host_log.emit("[连接] 串口已关闭")

    def _write_bytes(self, data: bytes) -> None:
        ser = self._ser
        if ser is None:
            raise RuntimeError("串口未连接")
        ser.write(data)
        ser.flush()

    def _read_byte_raw(self, timeout: float) -> int | None:
        ser = self._ser
        if ser is None:
            return None
        ser.timeout = max(0.0, timeout)
        data = ser.read(1)
        return data[0] if data else None

    def _idle_pump(self) -> None:
        ser = self._ser
        if ser is None:
            return
        try:
            waiting = ser.in_waiting
            if waiting > 0:
                data = ser.read(waiting)
                if data:
                    self._emit_events(self._assembler.feed(data))
        except serial.SerialException as exc:
            self._close_serial(silent=True)
            msg = f"串口断开: {exc}"
            self.connected_changed.emit(False, msg)
            self.host_log.emit(f"[错误] {msg}")

    def _emit_events(self, events: list[tuple[str, str]]) -> list[str]:
        lines: list[str] = []
        for kind, value in events:
            if kind == "progress":
                self.progress_changed.emit(int(value))
                continue
            stripped = value.strip()
            if not stripped or stripped == ">":
                continue
            self.line_received.emit(value)
            lines.append(value)
        return lines

    def _set_phase(self, text: str) -> None:
        self.phase_changed.emit(text)

    def _wait_line(
        self,
        predicate,
        timeout: float,
        cancel_event: threading.Event | None = None,
    ) -> tuple[str | None, bool]:
        """Reads byte-by-byte so that binary protocol bytes are never over-read."""
        deadline = time.monotonic() + timeout
        while not self._stop.is_set():
            if cancel_event is not None and cancel_event.is_set():
                return None, True
            remain = deadline - time.monotonic()
            if remain <= 0:
                return None, False
            value = self._read_byte_raw(min(0.05, remain))
            if value is None:
                continue
            events = self._assembler.feed(bytes((value,)))
            for line in self._emit_events(events):
                if predicate(line):
                    return line, False
        return None, True

    def _wait_marker_bytes(self, marker: bytes, timeout: float) -> bool:
        buf = bytearray()
        deadline = time.monotonic() + timeout
        while not self._stop.is_set():
            remain = deadline - time.monotonic()
            if remain <= 0:
                return False
            value = self._read_byte_raw(min(0.05, remain))
            if value is None:
                continue
            self._emit_events(self._assembler.feed(bytes((value,))))
            buf.append(value)
            if len(buf) > len(marker):
                del buf[0]
            if bytes(buf) == marker:
                return True
        return False

    # ── firmware menu operations ────────────────────────────────────────

    def _op_sync(self) -> tuple[bool, str]:
        self._set_phase("正在同步 Bootloader ...")
        self._assembler.reset()
        try:
            self._ser.reset_input_buffer()
        except Exception:
            pass

        start = time.monotonic()
        deadline = start + 4.0
        sent_menu_cmd = False

        self._write_bytes(b"\r")
        while time.monotonic() < deadline and not self._stop.is_set():
            line, cancelled = self._wait_line(lambda s: True, min(0.2, deadline - time.monotonic()))
            if cancelled:
                return False, "操作已停止"
            if line is not None:
                if is_menu_marker(line):
                    self._set_phase("Bootloader 已就绪")
                    return True, "已进入 Flashloader 菜单"
                if BOOT_WINDOW_MARKER in line:
                    self._write_bytes(CMD_MENU)
                    sent_menu_cmd = True
                    continue
            if (not sent_menu_cmd) and (time.monotonic() - start > 0.35):
                self._write_bytes(CMD_MENU)
                sent_menu_cmd = True

        return False, "未检测到 Flashloader 菜单。请复位设备，并在上电后 5 秒内重试同步"

    def _op_menu(self) -> tuple[bool, str]:
        self._set_phase("请求菜单 ...")
        self._write_bytes(CMD_MENU)
        line, _ = self._wait_line(is_menu_marker, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "未收到 Bootloader 菜单响应"
        return True, "菜单已刷新"

    def _op_info(self) -> tuple[bool, str]:
        self._set_phase("读取分区信息 ...")
        self._write_bytes(CMD_INFO)
        line, _ = self._wait_line(lambda s: INFO_END_MARKER in s, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "读取分区信息超时（请先同步进入 Bootloader）"
        return True, "读取分区信息完成"

    def _op_erase_staging(self) -> tuple[bool, str]:
        self._set_phase("擦除暂存区 ...")
        self._write_bytes(CMD_ERASE_STAGING)
        line, _ = self._wait_line(lambda s: ERASE_STAGING_MARKER in s, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "擦除暂存区超时"
        status = status_after(line, ERASE_STAGING_MARKER) or ""
        if is_status_ok(line, ERASE_STAGING_MARKER):
            return True, "暂存区已擦除"
        return False, f"擦除暂存区失败: {status}"

    def _op_install(self) -> tuple[bool, str]:
        self._set_phase("正在安装暂存区镜像到 APP_A ...")
        self.progress_changed.emit(0)
        self._write_bytes(CMD_INSTALL)
        line, _ = self._wait_line(lambda s: INSTALL_MARKER in s, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "安装超时"
        status = status_after(line, INSTALL_MARKER) or ""
        if is_status_ok(line, INSTALL_MARKER):
            self.progress_changed.emit(100)
            return True, "安装完成，APP_A 镜像有效"
        return False, f"安装失败: {status}"

    def _op_factory_reset(self) -> tuple[bool, str]:
        self._set_phase("等待恢复出厂确认 ...")
        self._write_bytes(CMD_FACTORY_RESET)
        if not self._wait_marker_bytes(FACTORY_PROMPT_MARKER, COMMAND_RESPONSE_TIMEOUT):
            return False, "等待恢复出厂确认提示超时"
        self._write_bytes(b"y")
        self._set_phase("正在恢复出厂（擦除 InfoPage / APP_A / 暂存区）...")
        line, _ = self._wait_line(lambda s: FACTORY_RESULT_MARKER in s, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "恢复出厂超时"
        status = status_after(line, FACTORY_RESULT_MARKER) or ""
        if is_status_ok(line, FACTORY_RESULT_MARKER):
            return True, "恢复出厂完成"
        return False, f"恢复出厂失败: {status}"

    def _op_boot_app(self) -> tuple[bool, str]:
        self._set_phase("请求启动 APP_A ...")
        self._write_bytes(CMD_BOOT_APP)

        def matches(line: str) -> bool:
            return (BOOT_APP_MARKER in line) or any(m in line for m in BOOT_APP_FAIL_MARKERS)

        line, _ = self._wait_line(matches, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "启动 APP_A 超时"
        if BOOT_APP_MARKER in line:
            self._set_phase("APP_A 已启动")
            return True, "已跳转到 APP_A"
        return False, line.strip()

    # ── upgrade flow ────────────────────────────────────────────────────

    def _op_download(self, path: str, auto_install: bool) -> tuple[bool, str]:
        try:
            data = Path(path).read_bytes()
        except OSError as exc:
            return False, f"读取固件失败: {exc}"

        size = len(data)
        if size == 0:
            return False, "固件文件为空"
        if size > MCU_APP_SIZE:
            return False, f"固件过大: {size} B，APP 分区上限为 {MCU_APP_SIZE} B"
        if size > DEFAULT_STAGING_SIZE:
            self.host_log.emit(
                f"[提示] 固件 {size} B 超过默认暂存区大小 {DEFAULT_STAGING_SIZE} B，"
                "若设备未扩大 MCU_BUFFER_SIZE 将写入失败"
            )

        filename = sanitize_filename(Path(path).name)
        self._set_phase("请求进入 YModem 下载模式 ...")
        self.progress_changed.emit(0)
        self._write_bytes(CMD_DOWNLOAD)

        line, _ = self._wait_line(lambda s: WAIT_YMODEM_MARKER in s, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "未进入 YModem 接收模式（请先同步进入 Bootloader 菜单）"

        self._set_phase(f"YModem 传输中: {filename} ({size} B) ...")

        def on_progress(done: int, total: int) -> None:
            self.progress_changed.emit(int(done * 100 / total) if total else 0)

        link = _WorkerLink(self)
        sender = YModemSender(
            link,
            filename,
            data,
            progress=on_progress,
            cancel_event=self._cancel,
        )
        try:
            sender.send()
        except YModemCancelled:
            self._wait_line(lambda s: DOWNLOAD_STATUS_MARKER in s, 2.0)
            self._set_phase("下载已取消")
            return False, "下载已取消"
        except YModemError as exc:
            line, _ = self._wait_line(lambda s: DOWNLOAD_STATUS_MARKER in s, 2.0)
            self._set_phase("下载失败")
            detail = status_after(line, DOWNLOAD_STATUS_MARKER) if line else None
            if detail:
                return False, f"YModem 传输失败: {exc}（设备: {detail}）"
            return False, f"YModem 传输失败: {exc}"

        self._set_phase("设备正在校验并登记暂存区镜像 ...")
        line, _ = self._wait_line(lambda s: REGISTER_MARKER in s, COMMAND_RESPONSE_TIMEOUT)
        if line is None:
            return False, "等待设备登记镜像超时"
        status = status_after(line, REGISTER_MARKER) or ""
        if not is_status_ok(line, REGISTER_MARKER):
            self._set_phase("镜像登记失败")
            return False, f"镜像登记失败: {status}"

        self.progress_changed.emit(100)
        self.host_log.emit(f"[下载] {filename} 传输完成，{size} B，设备 CRC 校验通过")

        if auto_install:
            ok, msg = self._op_install()
            if not ok:
                return False, f"下载成功，但安装失败: {msg}"
            return True, "固件已下载并安装到 APP_A，可点击“启动 APP”"

        return True, "固件已下载到暂存区，可点击“安装暂存区”"
