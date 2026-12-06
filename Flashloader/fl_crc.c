/**
 * @file fl_crc.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 主要提供CRC校验
 * @version 0.1
 * @date 2026-12-01
 * 
 * @copyright Copyright (c) 2026
 * 
 */


#include "fl_crc.h"

uint16_t fl_crc16_update(uint16_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;

    while (len-- != 0U) {
        crc ^= (uint16_t)((uint16_t)(*p++) << 8);
        for (uint8_t i = 0U; i < 8U; i++) {
            if ((crc & 0x8000U) != 0U) {
                crc = (uint16_t)((uint16_t)(crc << 1) ^ 0x1021U);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

uint16_t fl_crc16(const void *data, size_t len)
{
    return fl_crc16_update(0x0000, data, len);
}


/* 半字节查表：表只占 64 字节，速度是逐位算法的 4 倍 */
static const uint32_t s_crc32_nibble[16] = {
    0x00000000UL, 0x1DB71064UL, 0x3B6E20C8UL, 0x26D930ACUL,
    0x76DC4190UL, 0x6B6B51F4UL, 0x4DB26158UL, 0x5005713CUL,
    0xEDB88320UL, 0xF00F9344UL, 0xD6D6A3E8UL, 0xCB61B38CUL,
    0x9B64C2B0UL, 0x86D3D2D4UL, 0xA00AE278UL, 0xBDBDF21CUL
};

uint32_t fl_crc32_update(uint32_t crc, const void *data, size_t len)
{
    const uint8_t *p    = (const uint8_t *)data;
    size_t         tick = 0U;

    while (len-- != 0U) {
        crc ^= (uint32_t)(*p++);
        crc = (crc >> 4) ^ s_crc32_nibble[crc & 0x0FUL];
        crc = (crc >> 4) ^ s_crc32_nibble[crc & 0x0FUL];

        /* 1MB 镜像的 CRC 在低速主频下要几百毫秒，不能饿死看门狗 */
        if (++tick >= 4096U) {
            tick = 0U;
            //ADD_DRIVER_HERE
            // fl_port_wdg_feed();
        }
    }
    return crc;
}

uint32_t fl_crc32_final(uint32_t crc)
{
    return crc ^ 0xFFFFFFFFUL;
}

uint32_t fl_crc32(const void *data, size_t len)
{
    return fl_crc32_final(fl_crc32_update(FL_CRC32_INIT, data, len));
}


