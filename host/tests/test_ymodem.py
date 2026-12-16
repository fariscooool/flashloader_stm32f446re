from __future__ import annotations

import threading
import unittest
from collections import deque

from flashloader_host.crc import crc16_xmodem
from flashloader_host.protocol import ACK, CAN, CRC_REQUEST, EOT, NAK, SOH, STX
from flashloader_host.serial_worker import TextAssembler
from flashloader_host.ymodem import (
    BLOCK_128,
    BLOCK_1024,
    MAX_FILENAME_LEN,
    YModemCancelled,
    YModemError,
    YModemSender,
    build_header_payload,
    sanitize_filename,
)


class FakeFirmwareLink:
    """In-memory model of Flashloader/ymodem.c with one-byte-at-a-time reads."""

    def __init__(
        self,
        *,
        retry_block_seq: int | None = None,
        eot_nak_first: bool = True,
        abort_on_header: bool = False,
    ) -> None:
        self.out: deque[int] = deque(bytes((CRC_REQUEST,)))
        self.writes: list[bytes] = []
        self.received = bytearray()
        self.phase = "header"
        self.filename = ""
        self.declared_size = 0
        self.expected_seq = 1
        self.retry_block_seq = retry_block_seq
        self.retry_done = False
        self.eot_nak_first = eot_nak_first
        self.eot_count = 0
        self.abort_on_header = abort_on_header
        self.blocks: list[tuple[int, bytes]] = []
        self.done = False
        self.aborted = False

    def read_byte(self, timeout: float) -> int | None:
        if self.out:
            return self.out.popleft()
        return None

    def write(self, data: bytes) -> None:
        self.writes.append(bytes(data))
        if data == bytes((CAN, CAN)):
            self.aborted = True
            return
        if data == bytes((EOT,)):
            self._handle_eot()
            return
        self._handle_frame(data)

    def _handle_eot(self) -> None:
        if self.eot_nak_first and self.eot_count == 0:
            self.eot_count += 1
            self.out.append(NAK)
            return
        self.eot_count += 1
        self.out.append(ACK)
        self.phase = "close"
        self.out.append(CRC_REQUEST)

    def _handle_frame(self, data: bytes) -> None:
        block_type = data[0]
        if block_type == SOH:
            payload_len = BLOCK_128
        elif block_type == STX:
            payload_len = BLOCK_1024
        else:
            raise AssertionError(f"unexpected block type {block_type:#x}")

        if len(data) != 3 + payload_len + 2:
            raise AssertionError(f"unexpected frame length {len(data)}")
        seq = data[1]
        if (seq ^ data[2]) != 0xFF:
            self.out.append(NAK)
            return
        payload = data[3 : 3 + payload_len]
        expected_crc = (data[-2] << 8) | data[-1]
        if crc16_xmodem(payload) != expected_crc:
            self.out.append(NAK)
            return

        if self.phase == "header":
            self._parse_header(seq, payload)
            return
        if self.phase == "data":
            self._accept_data(seq, payload)
            return
        if self.phase == "close":
            if (seq == 0) and (payload[0] == 0):
                self.out.append(ACK)
                self.phase = "done"
                self.done = True
            return

    def _parse_header(self, seq: int, payload: bytes) -> None:
        if seq != 0:
            self.out.append(NAK)
            return
        if self.abort_on_header:
            self.out.extend((CAN, CAN))
            return
        nul = payload.index(0)
        self.filename = payload[:nul].decode("ascii")
        i = nul + 1
        # Match firmware: skip zeros, then parse decimal size digits.
        while i < len(payload) and payload[i] == 0:
            i += 1
        value = 0
        has_digits = False
        while i < len(payload) and 48 <= payload[i] <= 57:
            value = value * 10 + (payload[i] - 48)
            has_digits = True
            i += 1
        if not has_digits:
            self.out.append(NAK)
            return
        self.declared_size = value
        self.out.append(ACK)
        self.out.append(CRC_REQUEST)
        self.phase = "data"

    def _accept_data(self, seq: int, payload: bytes) -> None:
        if seq != self.expected_seq:
            self.out.append(NAK if seq != ((self.expected_seq - 1) & 0xFF) else ACK)
            return
        if (seq == self.retry_block_seq) and (not self.retry_done):
            self.retry_done = True
            self.out.append(NAK)
            return

        remain = self.declared_size - len(self.received)
        chunk = payload[: min(len(payload), remain)]
        self.received.extend(chunk)
        self.blocks.append((seq, payload))
        self.expected_seq = (self.expected_seq + 1) & 0xFF
        self.out.append(ACK)


def sender_kwargs(**overrides):
    kwargs = {
        "retry_limit": 3,
        "handshake_timeout": 0.2,
        "response_timeout": 0.2,
        "eot_timeout": 0.2,
    }
    kwargs.update(overrides)
    return kwargs


class YModemSenderTests(unittest.TestCase):
    def test_crc16_reference_value(self) -> None:
        self.assertEqual(crc16_xmodem(b"123456789"), 0x31C3)

    def test_header_matches_firmware_parser_layout(self) -> None:
        payload = build_header_payload("app.bin", 12345)
        self.assertEqual(len(payload), 128)
        self.assertEqual(payload[:7], b"app.bin")
        self.assertEqual(payload[7], 0)
        self.assertEqual(payload[8:13], b"12345")
        self.assertTrue(all(b == 0 for b in payload[13:]))

    def test_sanitize_filename_fits_firmware_buffer(self) -> None:
        long_name = "a" * 100 + ".bin"
        result = sanitize_filename(long_name)
        self.assertLessEqual(len(result.encode("ascii")), MAX_FILENAME_LEN)
        self.assertTrue(result.endswith(".bin"))
        self.assertEqual(sanitize_filename("中文固件.bin").encode("ascii").decode("ascii"), "____.bin")

    def test_full_transfer_with_retry_and_eot_handshake(self) -> None:
        data = bytes((i & 0xFF for i in range(3000)))
        link = FakeFirmwareLink(retry_block_seq=2)
        progress: list[tuple[int, int]] = []
        sender = YModemSender(
            link,
            "app.bin",
            data,
            progress=lambda done, total: progress.append((done, total)),
            **sender_kwargs(),
        )
        sender.send()

        self.assertTrue(link.done)
        self.assertFalse(link.aborted)
        self.assertEqual(link.filename, "app.bin")
        self.assertEqual(link.declared_size, len(data))
        self.assertEqual(bytes(link.received), data)
        self.assertEqual([seq for seq, _ in link.blocks], [1, 2, 3])
        # Receiver clips the final block to declared_size; verify SUB padding.
        last_payload = link.blocks[-1][1]
        tail = 3000 - 2 * BLOCK_1024
        self.assertEqual(last_payload[:tail], data[-tail:])
        self.assertTrue(all(b == 0x1A for b in last_payload[tail:]))
        self.assertEqual(link.eot_count, 2)
        self.assertEqual(progress[-1], (len(data), len(data)))

    def test_receiver_without_eot_nak_still_completes(self) -> None:
        data = b"\xAA" * 10
        link = FakeFirmwareLink(eot_nak_first=False)
        YModemSender(link, "small.bin", data, **sender_kwargs()).send()
        self.assertTrue(link.done)
        self.assertEqual(bytes(link.received), data)

    def test_cancel_sends_can_can(self) -> None:
        data = b"\x55" * (3 * BLOCK_1024)
        link = FakeFirmwareLink()
        cancel = threading.Event()

        def on_progress(done: int, total: int) -> None:
            if done > 0:
                cancel.set()

        sender = YModemSender(
            link,
            "app.bin",
            data,
            progress=on_progress,
            cancel_event=cancel,
            **sender_kwargs(),
        )
        with self.assertRaises(YModemCancelled):
            sender.send()
        self.assertTrue(link.aborted)
        self.assertEqual(link.writes[-1], bytes((CAN, CAN)))

    def test_receiver_can_aborts_transfer(self) -> None:
        link = FakeFirmwareLink(abort_on_header=True)
        sender = YModemSender(link, "app.bin", b"\x00" * 16, **sender_kwargs())
        with self.assertRaises(YModemError):
            sender.send()
        self.assertTrue(link.aborted)


class TextAssemblerTests(unittest.TestCase):
    def test_splits_lines_and_progress_across_chunks(self) -> None:
        assembler = TextAssembler()
        events: list[tuple[str, str]] = []
        events += assembler.feed(b" FlashLoader  V1.0.00\r\n[1] YModem")
        events += assembler.feed(b" download to staging\r\n\r  progress 4")
        events += assembler.feed(b"2%   \r  progress 100%   \r\n  install: OK\r\n> ")

        self.assertIn(("line", " FlashLoader  V1.0.00"), events)
        self.assertIn(("line", "[1] YModem download to staging"), events)
        self.assertIn(("progress", "42"), events)
        self.assertIn(("progress", "100"), events)
        self.assertIn(("line", "  install: OK"), events)
        self.assertNotIn(("line", ""), events)

    def test_unterminated_prompt_stays_buffered(self) -> None:
        assembler = TextAssembler()
        self.assertEqual(assembler.feed(b"continue? [y/N] "), [])
        events = assembler.feed(b"\r\n  factory reset: OK\r\n")
        self.assertEqual(events[0], ("line", "continue? [y/N]"))
        self.assertEqual(events[1], ("line", "  factory reset: OK"))


if __name__ == "__main__":
    unittest.main()
