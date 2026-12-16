from __future__ import annotations

import tempfile
import time
import unittest
from collections import deque
from pathlib import Path
from unittest import mock

from flashloader_host import serial_worker
from flashloader_host.serial_worker import SerialWorker
from test_ymodem import FakeFirmwareLink


class SilentSerial:
    def __init__(self) -> None:
        self.timeout = 0.0
        self.written = bytearray()

    def write(self, data: bytes) -> int:
        self.written.extend(data)
        return len(data)

    def flush(self) -> None:
        pass

    def read(self, size: int = 1) -> bytes:
        return b""


MENU_TEXT = (
    "\r\n=====================================\r\n"
    " FlashLoader  V1.00   MCU: STM32F446RET6\r\n"
    "=====================================\r\n"
    "\r\n"
    "[1] YModem download to staging\r\n"
    "[2] Show partition / image info\r\n"
    "[3] Install staging -> APP_A\r\n"
    "[4] Erase staging\r\n"
    "[5] Boot APP_A\r\n"
    "[6] Factory reset (erase info + staging)\r\n"
    "[?] Menu\r\n"
    "> "
)


class FakeFirmwareSerial:
    """Serial-port model combining the firmware text menu and YModem receiver."""

    def __init__(self) -> None:
        self.rx: deque[int] = deque()
        self.timeout = 0.0
        self.write_timeout = 2.0
        self.is_open = True
        self.mode = "boot"
        self.ym = FakeFirmwareLink(retry_block_seq=2)
        self.ym.out.clear()
        self.install_count = 0
        self.boot_count = 0

    @property
    def in_waiting(self) -> int:
        return len(self.rx)

    def _emit_text(self, text: str) -> None:
        self.rx.extend(text.encode("ascii"))

    def _emit_ym_output(self) -> None:
        while self.ym.out:
            self.rx.append(self.ym.out.popleft())

    def reset_input_buffer(self) -> None:
        self.rx.clear()

    def reset_output_buffer(self) -> None:
        pass

    def flush(self) -> None:
        pass

    def close(self) -> None:
        self.is_open = False

    def read(self, size: int = 1) -> bytes:
        out = bytearray()
        for _ in range(size):
            if not self.rx:
                break
            out.append(self.rx.popleft())
        return bytes(out)

    def write(self, data: bytes) -> int:
        if self.mode == "ymodem":
            self.ym.write(data)
            self._emit_ym_output()
            if self.ym.done:
                self.mode = "menu"
                size = len(self.ym.received)
                self._emit_text(
                    f"\r\n  received {size} bytes\r\n"
                    "\r\n  register image: OK\r\n"
                    "  image verified, use [3] to install\r\n"
                )
            return len(data)

        for value in data:
            if self.mode == "boot":
                self.mode = "menu"
                self._emit_text(MENU_TEXT)
                continue
            if self.mode == "factory_confirm":
                if value in (ord("y"), ord("Y")):
                    self.mode = "menu"
                    self._emit_text("\r\n  factory reset: OK\r\n")
                continue
            if self.mode != "menu":
                continue

            if value == ord("\r"):
                self._emit_text("\r\n  unknown command\r\n")
            elif value == ord("?"):
                self._emit_text(MENU_TEXT)
            elif value == ord("1"):
                self.mode = "ymodem"
                self._emit_text("\r\n  Waiting for YModem (SOH/STX, CRC mode)...\r\n")
                self.rx.append(0x43)  # 'C'
            elif value == ord("2"):
                self._emit_text(
                    "\r\n  --- partitions ---\r\n"
                    "  BL      08000000 - 0807FFFF\r\n"
                    "  INFO    08008000 - 0800FFFF  (2 pages x 16384B)\r\n"
                    "  APP_A   08010000 - 0807FFFF\r\n"
                    "  APP_B   00000000 - 00007FFF  (external)\r\n"
                )
            elif value == ord("3"):
                self.install_count += 1
                self._emit_text(
                    "\r\n  installing...\r\n"
                    "\r  progress 50%   "
                    "\r  progress 100%   "
                    "\r\n  install: OK\r\n"
                    "  APP_A is ready, reboot or use [5]\r\n"
                )
            elif value == ord("4"):
                self._emit_text("\r\n  erase staging: OK\r\n")
            elif value == ord("5"):
                self.boot_count += 1
                self._emit_text("\r\n  jumping to APP_A ...\r\n")
            elif value == ord("6"):
                self.mode = "factory_confirm"
                self._emit_text("\r\n  erase info page and staging, continue? [y/N] ")
        return len(data)


class SerialWorkerFlowTests(unittest.TestCase):
    def test_full_menu_and_upgrade_flow(self) -> None:
        payload = bytes((i * 7) & 0xFF for i in range(3000))
        with tempfile.TemporaryDirectory() as tmp:
            fw_path = Path(tmp) / "app.bin"
            fw_path.write_bytes(payload)

            ser = FakeFirmwareSerial()
            worker = SerialWorker()
            worker._ser = ser
            try:
                ok, msg = worker._op_sync()
                self.assertTrue(ok, msg)

                ok, msg = worker._op_info()
                self.assertTrue(ok, msg)

                ok, msg = worker._op_download(str(fw_path), auto_install=True)
                self.assertTrue(ok, msg)
                self.assertEqual(bytes(ser.ym.received), payload)
                self.assertEqual(ser.install_count, 1)
                self.assertIn("安装", msg)

                ok, msg = worker._op_erase_staging()
                self.assertTrue(ok, msg)

                ok, msg = worker._op_boot_app()
                self.assertTrue(ok, msg)
                self.assertEqual(ser.boot_count, 1)

                ok, msg = worker._op_factory_reset()
                self.assertTrue(ok, msg)
            finally:
                worker._ser = None

    def test_command_timeout_defaults_to_five_seconds(self) -> None:
        self.assertEqual(serial_worker.COMMAND_RESPONSE_TIMEOUT, 5.0)

    def test_factory_reset_times_out_without_response(self) -> None:
        ser = SilentSerial()
        worker = SerialWorker()
        worker._ser = ser
        try:
            with mock.patch.object(serial_worker, "COMMAND_RESPONSE_TIMEOUT", 0.1):
                start = time.monotonic()
                ok, msg = worker._op_factory_reset()
                elapsed = time.monotonic() - start
        finally:
            worker._ser = None

        self.assertFalse(ok)
        self.assertIn("超时", msg)
        self.assertLess(elapsed, 1.0)
        self.assertEqual(bytes(ser.written), b"6")

    def test_factory_reset_times_out_after_confirm_when_result_missing(self) -> None:
        class PromptOnlySerial(SilentSerial):
            def __init__(self) -> None:
                super().__init__()
                self._rx = deque()

            def write(self, data: bytes) -> int:
                written = super().write(data)
                if data == b"6":
                    self._rx.extend(b"continue? [y/N] ")
                return written

            def read(self, size: int = 1) -> bytes:
                if self._rx:
                    return bytes((self._rx.popleft(),))
                return b""

        ser = PromptOnlySerial()
        worker = SerialWorker()
        worker._ser = ser
        try:
            with mock.patch.object(serial_worker, "COMMAND_RESPONSE_TIMEOUT", 0.1):
                ok, msg = worker._op_factory_reset()
        finally:
            worker._ser = None

        self.assertFalse(ok)
        self.assertIn("超时", msg)
        self.assertEqual(bytes(ser.written), b"6y")

    def test_download_without_auto_install(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            fw_path = Path(tmp) / "app.bin"
            fw_path.write_bytes(b"\x11" * 10)

            ser = FakeFirmwareSerial()
            worker = SerialWorker()
            worker._ser = ser
            try:
                ok, msg = worker._op_sync()
                self.assertTrue(ok, msg)

                ok, msg = worker._op_download(str(fw_path), auto_install=False)
                self.assertTrue(ok, msg)
                self.assertEqual(ser.install_count, 0)
                self.assertEqual(bytes(ser.ym.received), fw_path.read_bytes())
            finally:
                worker._ser = None


if __name__ == "__main__":
    unittest.main()
