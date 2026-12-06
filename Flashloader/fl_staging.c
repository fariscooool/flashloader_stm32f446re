/**
 * @file fl_staging.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 将数据写到暂存区，暂存区分内外部FLASH，根据宏@ref FL_USE_EXT_FLASH区分
 * @version 0.1
 * @date 2026-12-05
 * 
 * @copyright Copyright (c) 2026
 * 
 */

 #include "fl_staging.h"
 #include "fl_crc.h"
 #include "config.h"
 #include "fl_flash.h"

static fl_status_t stg_begin(void *ctx, uint32_t size_hint)
{
    fl_staging_t *st = (fl_staging_t *)ctx;

    FL_UNUSED(size_hint);
    st->erased_until = MCU_BUFFER_START_ADDRESS;
    st->crc          = FL_CRC32_INIT;

    return FL_OK;
}

static fl_status_t stg_write(void *ctx, uint32_t offset, const uint8_t *data, uint32_t len)
{
    fl_staging_t *st = (fl_staging_t *)ctx;
    fl_status_t status;

    while (len > 0U)
    {
        uint32_t addr = MCU_BUFFER_START_ADDRESS + offset;

        if(addr >= st->erased_until)
        {
            uint32_t unit = fl_flash_erase_size(MCU_BUFFER_REGION, addr);
            uint32_t page_start;
            if(unit == 0)
            {
                return FL_EIO;
            }
            page_start = addr - (addr % unit);
            status = fl_flash_erase(MCU_BUFFER_REGION, page_start, unit);
            if(status != FL_OK)
            {
                return status;
            }
            st->erased_until = page_start + unit;
        }

        /* 一次写入不超过本页剩余空间，保证不会跨页 */
        {
            uint32_t room = st->erased_until - addr;
            uint32_t n    = (len < room)? len : room;
            
            status = fl_flash_write(MCU_BUFFER_REGION, addr, data, n);
            if(status != FL_OK)
            {
                return status;
            }
            st->crc = fl_crc32_update(st->crc, data, n);
            data    += n;
            offset  += n;
            len     -= n;
        }
    }
    return FL_OK;
    
}

void fl_staging_init(fl_staging_t *st)
{
    if(st == NULL)
    {
        return;
    }
    st->crc = FL_CRC32_INIT;
    st->erased_until= MCU_BUFFER_START_ADDRESS;
}

ym_sink_t fl_staging_sink(fl_staging_t *st)
{
    ym_sink_t sink;

    sink.begin = stg_begin;
    sink.ctx =st;
    sink.write = stg_write;

    return sink;
}

uint32_t fl_staging_crc32(const fl_staging_t *st)
{
    if(st == NULL)
    {
        return 0U;
    }
    return fl_crc32_final(st->crc);
}


