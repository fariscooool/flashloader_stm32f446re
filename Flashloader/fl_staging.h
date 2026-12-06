#ifndef __FL_STAGING_H__
#define __FL_STAGING_H__

#include <stdint.h>
#include <stddef.h>

#include "fl_type.h"
#include "ymodem.h"

/**
 * 暂存区（APP_B）写入器：把 YModem 的数据流边收边写进 flash，
 * 按需擦页（擦除单位由 fl_flash_erase_size() 决定），并同步累计 CRC32。
 * 不依赖串口，可单独测试。
 */
typedef struct {
    uint32_t erased_until;  /* 已擦除到的地址末尾 */
    uint32_t crc;           /* 接收数据的CRC32 */
} fl_staging_t;

/**
 * @brief 初始化Buffer区域loader参数
 * 
 * @param st 
 */
void fl_staging_init(fl_staging_t *st);

/**
 * @brief 参数绑定，获取staging的write\begin函数 和 ctx
 * 
 * @param st 
 * @return ym_sink_t 
 */
ym_sink_t fl_staging_sink(fl_staging_t *st);

/**
 * @brief 已接收数据的CRC32的终值
 * 
 * @param st 
 * @return uint32_t 
 */
uint32_t fl_staging_crc32(const fl_staging_t *st);

#endif