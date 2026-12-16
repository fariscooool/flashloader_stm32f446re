"""YModem sender compatible with Flashloader/ymodem.c (receiver side)."""

from __future__ import annotations

import os
import threading
import time
from typing import Callable, Protocol

from .crc import crc16_xmodem
from .protocol import (
    ACK,
    CAN,
    CRC_REQUEST,
    EOT,
    MAX_FILENAME_LEN,
    NAK,
    SOH,
    STX,
    SUB,
)

BLOCK_128 = 128
BLOCK_1024 = 1024


class YModemError(Exception):
    """YModem transfer failed."""


class YModemCancelled(YModemError):
    """Transfer cancelled by the host user."""


class YModemLink(Protocol):
    def read_byte(self, timeout: float) -> int | None:
        ...

    def write(self, data: bytes) -> None:
        ...


def sanitize_filename(name: str) -> str:
    base = os.path.basename(name.replace("\\", "/"))
    clean = "".join(ch if 32 <= ord(ch) < 127 and ch != "\x00" else "_" for ch in base)
    clean = clean.strip() or "firmware.bin"
    raw = clean.encode("ascii")
    if len(raw) <= MAX_FILENAME_LEN:
        return clean

    stem, ext = os.path.splitext(clean)
    ext_raw = ext.encode("ascii")
    if len(ext_raw) > 16:
        ext_raw = b""
        stem = clean
    stem_raw = stem.encode("ascii")[: MAX_FILENAME_LEN - len(ext_raw)]
    return (stem_raw + ext_raw).decode("ascii")


def build_header_payload(filename: str, size: int) -> bytes:
    if not filename:
        raise ValueError("filename is empty")
    try:
        name_raw = filename.encode("ascii")
    except UnicodeEncodeError as exc:
        raise ValueError("filename must be ASCII") from exc
    if len(name_raw) > MAX_FILENAME_LEN:
        raise ValueError(f"filename exceeds {MAX_FILENAME_LEN} bytes")
    if size <= 0:
        raise ValueError("image size must be greater than zero")

    payload = bytearray(BLOCK_128)
    payload[: len(name_raw)] = name_raw
    size_raw = str(size).encode("ascii")
    offset = len(name_raw) + 1
    payload[offset : offset + len(size_raw)] = size_raw
    return bytes(payload)


def make_frame(block_type: int, seq: int, payload: bytes) -> bytes:
    if block_type == SOH:
        if len(payload) != BLOCK_128:
            raise ValueError("SOH payload must be 128 bytes")
    elif block_type == STX:
        if len(payload) != BLOCK_1024:
            raise ValueError("STX payload must be 1024 bytes")
    else:
        raise ValueError("unsupported block type")

    crc = crc16_xmodem(payload)
    header = bytes((block_type, seq & 0xFF, (~seq) & 0xFF))
    return header + payload + bytes(((crc >> 8) & 0xFF, crc & 0xFF))


class YModemSender:
    """Sends one file using the same handshake/timing rules as ym_receive()."""

    def __init__(
        self,
        link: YModemLink,
        filename: str,
        data: bytes,
        *,
        block_size: int = BLOCK_1024,
        retry_limit: int = 10,
        handshake_timeout: float = 15.0,
        response_timeout: float = 5.0,
        eot_timeout: float = 5.0,
        progress: Callable[[int, int], None] | None = None,
        cancel_event: threading.Event | None = None,
    ) -> None:
        if block_size not in (BLOCK_128, BLOCK_1024):
            raise ValueError("block_size must be 128 or 1024")
        if not data:
            raise ValueError("data is empty")

        self._link = link
        self._filename = filename
        self._data = data
        self._block_size = block_size
        self._block_type = STX if block_size == BLOCK_1024 else SOH
        self._retry_limit = max(1, retry_limit)
        self._handshake_timeout = handshake_timeout
        self._response_timeout = response_timeout
        self._eot_timeout = eot_timeout
        self._progress = progress
        self._cancel = cancel_event or threading.Event()

    def send(self) -> None:
        try:
            self._send_header()
            self._send_data()
            self._send_eot_and_close()
        except YModemCancelled:
            self._send_cancel()
            raise
        except YModemError:
            self._send_cancel()
            raise

    def _send_cancel(self) -> None:
        try:
            self._link.write(bytes((CAN, CAN)))
        except Exception:
            pass

    def _check_cancel(self) -> None:
        if self._cancel.is_set():
            raise YModemCancelled("传输已取消")

    def _read_until(self, deadline: float) -> int | None:
        while True:
            self._check_cancel()
            remain = deadline - time.monotonic()
            if remain <= 0:
                return None
            value = self._link.read_byte(min(0.05, remain))
            if value is not None:
                return value
            time.sleep(0.001)

    def _handle_can(self, first: int) -> bool:
        if first != CAN:
            return False
        # ym_abort() always sends two CAN bytes; keep reading briefly in case
        # the second byte is split across USB-UART packets.
        deadline = time.monotonic() + 0.2
        while True:
            value = self._read_until(deadline)
            if value is None:
                return False
            if value == CAN:
                raise YModemError("接收端中止传输 (CAN CAN)")
            if value not in (ACK, NAK, CRC_REQUEST):
                return False

    def _wait_for_c(self, timeout: float) -> bool:
        deadline = time.monotonic() + timeout
        noise = 0
        while True:
            value = self._read_until(deadline)
            if value is None:
                return False
            if value == CRC_REQUEST:
                return True
            if value == CAN:
                self._handle_can(value)
                continue
            if value in (SOH, STX, EOT):
                noise += 1
                if noise > 32:
                    return False

    def _wait_response(self, timeout: float) -> str | None:
        deadline = time.monotonic() + timeout
        while True:
            value = self._read_until(deadline)
            if value is None:
                return None
            if value == ACK:
                return "ack"
            if value == NAK:
                return "nak"
            if value == CAN:
                self._handle_can(value)
                continue
            # Ignore stray 'C' and line noise while waiting for ACK/NAK.

    def _send_header(self) -> None:
        payload = build_header_payload(self._filename, len(self._data))
        frame = make_frame(SOH, 0, payload)

        if not self._wait_for_c(self._handshake_timeout):
            raise YModemError("等待接收端握手字符 'C' 超时")

        for _ in range(self._retry_limit + 1):
            self._check_cancel()
            self._link.write(frame)
            response = self._wait_response(self._response_timeout)
            if response == "ack":
                if not self._wait_for_c(self._response_timeout):
                    raise YModemError("文件头已应答，但未收到数据阶段请求字符 'C'")
                return
            if response == "nak":
                continue
            # Timeout: resend header.
        raise YModemError("发送 YModem 文件头失败（重试次数耗尽）")

    def _send_data(self) -> None:
        total = len(self._data)
        seq = 1
        offset = 0

        while offset < total:
            chunk = self._data[offset : offset + self._block_size]
            payload = chunk + bytes((SUB,)) * (self._block_size - len(chunk))
            frame = make_frame(self._block_type, seq, payload)

            for attempt in range(self._retry_limit + 1):
                self._check_cancel()
                self._link.write(frame)
                response = self._wait_response(self._response_timeout)
                if response == "ack":
                    offset += len(chunk)
                    if self._progress is not None:
                        self._progress(offset, total)
                    seq = (seq + 1) & 0xFF
                    break
                if attempt >= self._retry_limit:
                    raise YModemError(f"数据块 {seq} 重试次数耗尽")
                # NAK or timeout: resend the current block with the same seq.
            else:
                raise YModemError("数据块发送失败")

    def _send_eot_and_close(self) -> None:
        for _ in range(self._retry_limit * 2 + 2):
            self._check_cancel()
            self._link.write(bytes((EOT,)))
            response = self._wait_response(self._eot_timeout)
            if response == "ack":
                break
            # First EOT may be answered with NAK (YM_EOT_NAK_FIRST = 1);
            # resend EOT until the receiver acknowledges it.
        else:
            raise YModemError("EOT 未被接收端确认")

        empty_frame = make_frame(SOH, 0, bytes(BLOCK_128))
        for _ in range(self._retry_limit + 1):
            if not self._wait_for_c(self._response_timeout):
                raise YModemError("等待批次结束请求字符 'C' 超时")
            self._link.write(empty_frame)
            response = self._wait_response(self._response_timeout)
            if response == "ack":
                return
        raise YModemError("批次结束空帧未被确认")
