#ifndef     __FL_CRC_H__
#define     __FL_CRC_H__

#include <stdint.h>
#include <stddef.h>

#define FL_CRC32_INIT       0xFFFFFFFFUL

/**
 * CRC16/CCITT-FALSE 之外，这里用的是 CRC-16/XMODEM：
 *   poly=0x1021, init=0x0000, refin=false, refout=false, xorout=0x0000
 * 正是 YModem 使用的 CRC16。
 */

uint16_t fl_crc16(const void *data, size_t len);

/** 标准 CRC-32（IEEE 802.3）：poly=0xEDB88320, init=0xFFFFFFFF, xorout=0xFFFFFFFF */

uint32_t fl_crc32_final(uint32_t crc);

uint32_t fl_crc32(const void *data, size_t len);

uint32_t fl_crc32_update(uint32_t crc, const void *data, size_t len);

uint16_t fl_crc16_update(uint16_t crc, const void *data, size_t len);

#endif
