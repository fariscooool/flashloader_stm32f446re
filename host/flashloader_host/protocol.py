"""Constants and text-protocol helpers matching Flashloader firmware."""

from __future__ import annotations

# YModem control bytes
SOH = 0x01
STX = 0x02
EOT = 0x04
ACK = 0x06
NAK = 0x15
CAN = 0x18
CRC_REQUEST = 0x43  # 'C'
SUB = 0x1A

# Serial menu commands
CMD_DOWNLOAD = b"1"
CMD_INFO = b"2"
CMD_INSTALL = b"3"
CMD_ERASE_STAGING = b"4"
CMD_BOOT_APP = b"5"
CMD_FACTORY_RESET = b"6"
CMD_MENU = b"?"

# MCU memory layout from Flashloader/config.h
MCU_FLASH_SIZE = 0x00080000
MCU_FLASHLOADER_SIZE = 0x00008000
MCU_INFO_PAGE_SIZE = 0x00004000
FL_INFO_PAGE_COUNT = 2
MCU_APP_START_ADDRESS = 0x08000000 + MCU_FLASHLOADER_SIZE + MCU_INFO_PAGE_SIZE * FL_INFO_PAGE_COUNT
MCU_APP_SIZE = MCU_FLASH_SIZE - MCU_FLASHLOADER_SIZE - MCU_INFO_PAGE_SIZE * FL_INFO_PAGE_COUNT
# Default staging buffer when FL_USE_EXT_FLASH = 1 in config.h
DEFAULT_STAGING_SIZE = 0x00008000

# Firmware YModem filename buffer is 64 bytes; ym_prase_header() needs a NUL
# inside the first 63 bytes, so the usable filename length is 62 bytes.
MAX_FILENAME_LEN = 62

# Firmware text markers
BANNER_MARKER = "FlashLoader"
MENU_MARKER = "YModem download to staging"
BOOT_WINDOW_MARKER = "press any key to enter bootloader"
WAIT_YMODEM_MARKER = "Waiting for YModem"
REGISTER_MARKER = "register image:"
INSTALL_MARKER = "install:"
ERASE_STAGING_MARKER = "erase staging:"
FACTORY_PROMPT_MARKER = b"continue? [y/N]"
FACTORY_RESULT_MARKER = "factory reset:"
INFO_END_MARKER = "APP_B"
BOOT_APP_MARKER = "jumping to APP_A"
BOOT_APP_FAIL_MARKERS = ("no image", "APP_A is not bootable")
DOWNLOAD_STATUS_MARKER = "download:"


def is_menu_marker(line: str) -> bool:
    return (MENU_MARKER in line) or (BANNER_MARKER in line)


def status_after(line: str, marker: str) -> str | None:
    if marker not in line:
        return None
    return line.split(marker, 1)[1].strip()


def is_status_ok(line: str, marker: str) -> bool:
    status = status_after(line, marker)
    return (status is not None) and (status.upper() == "OK")
