/**
 * @file fl_info.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief Info Page 参数处理
 * @version 0.1
 * @date 2026-12-05
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include "fl_info.h"

#include <string.h>

#include "fl_crc.h"
#include "fl_flash.h"
#include "config.h"



#define FL_INFO_CRC_OFFSET          offsetof(fl_info_record_t, crc)

FL_STATIC_ASSERT((sizeof(fl_info_record_t) == 64U), "fl_info_record_t must stay 64 bytes");
FL_STATIC_ASSERT((FL_INFO_CRC_OFFSET == 60U), "fl_info_record_t layout changed");
FL_STATIC_ASSERT((sizeof(fl_info_record_t) < MCU_INFO_PAGE_SIZE), "record does not fit in one InfoPage");

static struct
{
    fl_info_record_t    rec;
    int                 valid;  /* 确认当前Info Page是否有效 */
    int                 page;   /* 当前有效记录所在的页号 */
}s_ctx;

//内部函数

static uint32_t page_addr(uint32_t index)
{
    return MCU_INFO_PAGE_START_ADDRESS + (index * MCU_INFO_PAGE_SIZE);
}

static int seq_after(uint16_t a, uint16_t b)
{
    return (int16_t)((uint16_t)(a - b)) > 0;
}

static int record_ok(const fl_info_record_t *rec)
{
    if(rec->magic != FL_INFO_MAGIC)
    {
        return 0;
    }
    if(rec->version != FL_INFO_VERSION)
    {
        return 0;
    }
    if(rec->state > (uint8_t)FL_IMG_INVALID)
    {
        return 0;
    }
    /* 分区表被改过之后，旧记录指向的地址不再有意义 */
    if(rec->app_base != MCU_APP_START_ADDRESS)
    {
        return 0;
    }
    if(rec->stg_base != MCU_BUFFER_START_ADDRESS)
    {
        return 0;
    }
    return fl_crc32(rec, FL_INFO_CRC_OFFSET) == rec->crc;
}

static fl_status_t page_read(uint32_t index, fl_info_record_t *out)
{
    return fl_flash_read(FL_REGION_MCU, page_addr(index), out, sizeof(*out));
}

static fl_status_t page_write(uint32_t index, const fl_info_record_t *rec)
{
    fl_info_record_t check;
    fl_status_t st;

    st = fl_flash_erase(FL_REGION_MCU, page_addr(index), MCU_INFO_PAGE_SIZE);
    if(st != FL_OK)
    {
        return st;
    }
    st = fl_flash_write(FL_REGION_MCU, page_addr(index), rec, sizeof(*rec));
    if(st != FL_OK)
    {
        return st;
    }
    /* 回读校验 */
    memset(&check, 0, sizeof(check));
    st = fl_flash_read(FL_REGION_MCU, page_addr(index), &check, sizeof(check));
    if(st != FL_OK)
    {
        return st;
    }
    if(memcmp(&check, rec, sizeof(check)) != 0)
    {
        return FL_EIO;
    }
    return FL_OK;
}

//对外接口

void fl_info_default(fl_info_record_t *rec)
{
    if(rec == NULL)
    {
        return;
    }
    memset(rec, 0, sizeof(*rec));
    rec->magic      = FL_INFO_MAGIC;
    rec->version    = FL_INFO_VERSION;
    rec->state      = (uint8_t) FL_IMG_EMPTY;
    rec->app_base   = MCU_APP_START_ADDRESS;
    rec->stg_base   = MCU_BUFFER_START_ADDRESS;
    rec->crc = fl_crc32(rec, FL_INFO_CRC_OFFSET);
}

fl_status_t fl_info_load(void)
{
    fl_info_record_t    rec;
    int                 best = -1;
    uint16_t            best_seq = 0;
    fl_status_t         st;

    memset(&s_ctx, 0, sizeof(s_ctx));
    

    if(!fl_flash_present(FL_REGION_MCU)){
        return FL_ENOTSUP;
    }

    for(int i = 0; i < FL_INFO_PAGE_COUNT; i++)
    {
        memset(&rec, 0, sizeof(rec));
        st = page_read(i, &rec);
        if((st != FL_OK) || !record_ok(&rec))
        {
            continue;
        }
        if((best < 0) || seq_after(rec.seq, best_seq)) 
        {
            best = (int)i;
            best_seq = rec.seq;
            s_ctx.rec = rec;
        }
    }
    
    if(best < 0)
    {
        return FL_ENOIMG;
    }
    s_ctx.valid = 1;
    s_ctx.page = best;
    return FL_OK;

}

const fl_info_record_t *fl_info_get(void)
{
    return &s_ctx.rec;
}

int fl_info_valid(void)
{
    return s_ctx.valid;
}

fl_status_t fl_info_commit(const fl_info_record_t *rec)
{
    fl_info_record_t next;
    uint32_t         target;
    fl_status_t      st;

    if(rec == NULL){
        return FL_EINVAL;
    }
    if(!fl_flash_present(FL_REGION_MCU))
    {
        return FL_ENOTSUP;
    }

    next = *rec;
    next.magic = FL_INFO_MAGIC;
    next.version = FL_INFO_VERSION;
    next.seq = s_ctx.valid? ((uint16_t)s_ctx.rec.seq + 1U) : 1U;

    target = s_ctx.valid? ((s_ctx.page + 1U) % (int)FL_INFO_PAGE_COUNT) : 0U;

    next.crc = fl_crc32(&next, FL_INFO_CRC_OFFSET);

    st = page_write(target, &next);
    if(st != FL_OK)
    {
        return st;
    }

    s_ctx.rec   = next;
    s_ctx.valid = 1;
    s_ctx.page  = (int)target;

    return FL_OK;
}

fl_status_t fl_info_update(void (*mutator)(fl_info_record_t *rec))
{
    fl_info_record_t next;

    if(mutator == NULL)
    {
        return FL_EINVAL;
    }
    if(s_ctx.valid)
    {
        next = s_ctx.rec;
    }
    else
    {
        fl_info_default(&next);
    }
    mutator(&next);
    return fl_info_commit(&next);
}

fl_status_t fl_info_erase_all(void)
{
    fl_status_t st;
    uint32_t i;
    
    if(!fl_flash_present(FL_REGION_MCU))
    {
        return FL_ENOTSUP;
    }

    for(i = 0; i < FL_INFO_PAGE_COUNT; i++)
    {
        st = fl_flash_erase(FL_REGION_MCU, page_addr(i), MCU_INFO_PAGE_SIZE);
        if(st != FL_OK)
        {
            return st;
        }
    }
    memset(&s_ctx, 0, sizeof(s_ctx));
    return FL_OK;
}

uint32_t fl_info_record_size(void)
{
    return (uint32_t)sizeof(fl_info_record_t);
}