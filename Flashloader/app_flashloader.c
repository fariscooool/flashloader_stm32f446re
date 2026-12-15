/**
 * @file app_flashloader.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-12-06
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include "app_flashloader.h"

#include "fl_crc.h"
#include "fl_flash.h"
#include "fl_port.h"

#define FL_COPY_CHUNK   512U

static fl_boot_progress_cb_t s_progress_cb = NULL;

void fl_boot_set_progress_cb(fl_boot_progress_cb_t cb)
{
    s_progress_cb = cb;
}

static void report_progress(uint32_t done, uint32_t total)
{
    if (s_progress_cb != NULL) {
        s_progress_cb(done, total);
    }

    fl_port_wdg_feed();
}

//计算某个区域[base, base+size) 的CRC32
static fl_status_t region_crc32(fl_region_t region, uint32_t base, uint32_t size, uint32_t *out)
{
    static uint8_t buf[FL_COPY_CHUNK];
    uint32_t       crc = FL_CRC32_INIT;
    uint32_t       off = 0U;
    fl_status_t    st;

    while (off < size)
    {
        uint32_t chunk = size - off;
        if(chunk > FL_COPY_CHUNK)
        {
            chunk = FL_COPY_CHUNK;
        }
        st = fl_flash_read(region, base + off, buf, chunk);
        if(st != FL_OK)
        {
            return st;
        }
        crc = fl_crc16_update(crc, buf, chunk);
        off += chunk;
        fl_port_wdg_feed();
    }
    *out = fl_crc32_final(crc);
    return FL_OK;
}

/* 向量表检查，初始MSP必须要在RAM地址范围内，复位向量必须落在APP区地址范围内 */
static int vector_looks_valid(void)
{
    uint32_t vector[2] = {0, 0};

    fl_status_t st;

    st = fl_flash_read(FL_REGION_MCU, MCU_APP_START_ADDRESS, vector, sizeof(vector));
    if(st != FL_OK)
    {
        return 0;
    }
    if((vector[0] <= MCU_RAM_START_ADDRESS) ||
       (vector[0] > MCU_RAM_END_ADDRESS + 1U) ||
       (vector[0] & 0x07U) != 0)
    {
        return 0;
    }
    if(((vector[1] & 1U) == 0U) ||
       ((vector[1] & ~1UL) < MCU_APP_START_ADDRESS) ||
       ((vector[1] & ~1UL) > MCU_APP_END_ADDRESS))
    {
        return 0;
    }
    return 1;
}

static int app_image_intact(const fl_info_record_t *rec)
{
    uint32_t crc = 0U;

    if((rec->app_size == 0U) || (rec->app_size > MCU_APP_SIZE))
    {
        return 0;
    }
    if(!vector_looks_valid())
    {
        return 0;
    }
    if(region_crc32(FL_REGION_MCU, MCU_APP_START_ADDRESS, rec->app_size, &crc) != FL_OK)
    {
        return 0;
    }
    return (crc == rec->app_crc32);
}

/* Info Page 丢失时，从A区镜像反推一条记录（整区CRC，避免依赖长度） */
static fl_status_t recover_from_app(void)
{
    fl_info_record_t rec;
    uint32_t crc;

    if(!vector_looks_valid())
    {
        return FL_ENOIMG;
    }
    if(region_crc32(FL_REGION_MCU, MCU_APP_START_ADDRESS, MCU_APP_SIZE, &crc) != FL_OK)
    {
        return FL_EIO;
    }

    fl_info_default(&rec);
    rec.state       = (uint8_t)FL_IMG_VALID;
    rec.app_crc32   = crc;
    rec.app_base    = MCU_APP_START_ADDRESS;
    rec.app_size    = MCU_APP_SIZE;
    rec.boot_tries  = 0U;
    return fl_info_commit(&rec);
}

/** 把 [from, APP_A_END] 范围内的内容从暂存区补写到 A 区 */
static fl_status_t copy_staging_to_app(uint32_t from, uint32_t total)
{
    static uint8_t  buf[FL_COPY_CHUNK];
    fl_status_t     st;
    uint32_t        off         = from;
    uint32_t        last_save   = from;

    while (off < total)
    {
        uint32_t chunk = total - off;
        if(chunk > FL_COPY_CHUNK)
        {
            chunk = FL_COPY_CHUNK;
        }
        st = fl_flash_read(MCU_BUFFER_REGION, MCU_BUFFER_START_ADDRESS + off, buf, chunk);
        if(st != FL_OK)
        {
            return st;
        }
        st = fl_flash_write(FL_REGION_MCU, MCU_APP_START_ADDRESS + off, buf, chunk);
        if(st != FL_OK)
        {
            return st;
        }
        off += chunk;

        if((off - last_save) >= FL_UPDATE_PROGRESS_STEP) {
            fl_info_record_t rec = *fl_info_get();
            rec.load_progress = off;
            st = fl_info_commit(&rec);
            if(st != FL_OK)
            {
                return st;
            }
            last_save = off;
        }
        report_progress(off, total);
    }

    return FL_OK;
}

/* ————————————————对外接口—————————————————————————————— */

fl_status_t fl_boot_init(void)
{
    fl_status_t st;

    // 绑定flash驱动
    st = fl_flash_init();
    if(st != FL_OK)
    {
        return st;
    }

    // 加载并确认Info Page参数
    st = fl_info_load();
    if(st == FL_OK)
    {
        return FL_OK;
    }
    if(st != FL_ENOIMG)
    {
        return st;
    }

    // InfoPage丢失，从APP区反推
    return recover_from_app();

}

int fl_boot_update_pending(void)
{
    const fl_info_record_t *rec = fl_info_get();

    if(!fl_info_valid())
    {
        return 0;
    }

    // 检查保存的Info Page状态，如果上次掉电前是准备搬运或者LOADING状态，就继续执行数据搬运
    return ((rec->state == (uint8_t )FL_IMG_READY) || (rec->state == (uint8_t)FL_IMG_LOADING));
}

fl_status_t fl_boot_apply_update(void)
{
    const fl_info_record_t *cur = fl_info_get();
    fl_info_record_t        rec;
    uint32_t                start;
    uint32_t                unit;
    uint32_t                crc = 0U;
    fl_status_t             st;

    if(!fl_info_valid())
    {
        return FL_ENOIMG;
    }
    if((cur->state != (uint8_t)FL_IMG_READY) && (cur->state != (uint8_t)FL_IMG_LOADING))
    {
        return FL_EBADSTATE;
    }
    if((cur->stg_size == 0U) || (cur->stg_size > MCU_APP_SIZE))
    {
        return FL_EINVAL;
    }

    rec = *cur;

    /* 记录里的进度不可能超过镜像长度；越界说明记录被破坏，从头搬 */
    if(rec.load_progress > rec.stg_size)
    {
        rec.load_progress = 0;
    }

    /* 续搬：把进度向下对齐到擦除页边界，这一页会重新擦写 */
    start = MCU_APP_START_ADDRESS + rec.load_progress;
    unit = fl_flash_erase_size(FL_REGION_MCU, start);
    if(unit == 0)
    {
        return FL_EIO;
    }
    // 退到能够擦除的地址首位
    if((start % unit) != 0U)
    {
        start -= (start % unit);
    }

    rec.state = (uint8_t)FL_IMG_LOADING;
    rec.load_progress = start - MCU_APP_START_ADDRESS;
    st = fl_info_commit(&rec);
    if(st != FL_OK)
    {
        return st;
    }

    /* 只擦到镜像末尾所在页，别把整个 A 区都擦一遍浪费时间 */
    {
        uint32_t img_end    = MCU_APP_START_ADDRESS + rec.stg_size;
        uint32_t tail       = fl_flash_erase_size(FL_REGION_MCU, img_end - 1U);
        uint32_t erase_to   = img_end;

        if(tail == 0)
        {
            return FL_EIO;
        }
        erase_to = FL_ALIGN_UP(erase_to, tail);
        if(erase_to > (MCU_APP_END_ADDRESS + 1U))
        {
            erase_to = MCU_APP_END_ADDRESS + 1U;
        }
        st = fl_flash_erase(FL_REGION_MCU, start, erase_to - start);
        if(st != FL_OK)
        {
            return st;
        }
    }

    st = copy_staging_to_app(rec.load_progress, rec.stg_size);
    if(st != FL_OK)
    {
        return st;
    }

    //搬运完成后复核
    st = region_crc32(FL_REGION_MCU, MCU_APP_START_ADDRESS, rec.stg_size, &crc);
    if(st != FL_OK)
    {
        return st;
    }
    if(crc != rec.stg_crc32)
    {
        rec.state = (uint8_t)FL_IMG_INVALID;
        (void)fl_info_commit(&rec);
        return FL_ECRC;
    }

    rec.state           = (uint8_t)FL_IMG_VALID;
    rec.app_base        = MCU_APP_START_ADDRESS;
    rec.app_size        = rec.stg_size;
    rec.app_crc32       = rec.stg_crc32;
    rec.load_progress   = 0U;
    rec.boot_tries      = 0U;
    return fl_info_commit(&rec);
}

int fl_boot_app_callable(void)
{
    const fl_info_record_t *rec = fl_info_get();
    uint32_t                crc = 0U;

    if(!fl_info_valid() || (rec->state != (uint8_t)FL_IMG_VALID))
    {
        return 0;
    }
    if((rec->app_size == 0) || (rec->app_size > MCU_APP_SIZE))
    {
        return 0;
    }
    if(rec->boot_tries >= FL_APP_MAX_BOOT_TRIES)
    {
        return 0;
    }
    if(!vector_looks_valid())
    {
        return 0;
    }
#if (FL_VERIFY_APP_CRC_ON_BOOT != 0)
    if(region_crc32(FL_REGION_MCU, MCU_APP_START_ADDRESS, rec->app_size, &crc) != FL_OK)
    {
        return 0;
    }
    if(crc != rec->app_crc32)
    {
        return 0;
    }
#endif
    return 1;
}

void fl_boot_jump(void)
{
    fl_info_record_t rec;

    if(!fl_info_valid())
    {
        return;
    }
    rec = *fl_info_get();
    rec.boot_tries++;
    (void)fl_info_commit(&rec);

    fl_port_jump_to_app(MCU_APP_START_ADDRESS);
}

fl_status_t fl_boot_confirm(void)
{
    fl_info_record_t rec;
    
    if(!fl_info_valid())
    {
        return FL_ENOIMG;
    }
    rec = *fl_info_get();
    if(rec.state != (uint8_t)FL_IMG_VALID)
    {
        return FL_EBADSTATE;
    }
    rec.boot_tries = 0U;
    return fl_info_commit(&rec);
}

fl_status_t  fl_boot_reset_boot_tries(void)
{
    fl_info_record_t rec;

    if(!fl_info_valid())
    {
        return FL_ENOIMG;
    }
    rec = *fl_info_get();
    rec.boot_tries = 0U;
    return fl_info_commit(&rec);
}

fl_status_t fl_boot_verify_staging(void)
{
    const fl_info_record_t *cur = fl_info_get();
    uint32_t                crc = 0U;
    fl_status_t             st;

    if(!fl_info_valid())
    {
        return FL_ENOIMG;
    }
    if(cur->stg_size == 0)
    {
        return FL_ENOIMG;
    }
    if(cur->stg_size > MCU_BUFFER_SIZE)
    {
        return FL_EINVAL;
    }
    st = region_crc32(MCU_BUFFER_REGION, MCU_BUFFER_START_ADDRESS, cur->stg_size, &crc);
    if(st != FL_OK)
    {
        return st;
    }
    return (crc == cur->stg_crc32)? FL_OK : FL_ECRC;
}

fl_status_t fl_boot_begin_download()
{
    fl_info_record_t rec;

    if(!fl_info_valid())
    {
        return FL_ENOIMG;
    }
    rec = *fl_info_get();
    
    /* 待安装的镜像被这次下载覆盖了，取消它 */
    if(rec.state == (uint8_t)FL_IMG_READY)
    {
        rec.state = (rec.app_size != 0)? (uint8_t)FL_IMG_VALID : (uint8_t)FL_IMG_EMPTY;
    }
    else if(rec.state == (uint8_t)FL_IMG_LOADING)
    {
        /*
         * 搬运可能已经擦掉/覆盖了一部分 A 区，app_size/app_crc32 描述的内容未必还在，
         * 必须实测才能认 VALID：只有"刚置 LOADING、还没开擦"这种情形能被救回来。
         */
        if(app_image_intact(&rec))
        {
            rec.state = (uint8_t)FL_IMG_VALID;
        }
        else
        {
            rec.state     = (uint8_t)FL_IMG_EMPTY;
            rec.app_size  = 0U;
            rec.app_crc32 = 0U;
        }
    }
    rec.stg_size      = 0U;
    rec.stg_crc32     = 0U;
    rec.load_progress = 0U;
    return fl_info_commit(&rec);
}

fl_status_t fl_boot_register_image(uint32_t size, uint32_t crc32)
{
    fl_info_record_t    rec;
    uint32_t            crc = 0U;
    fl_status_t         st;

    if((size == 0) || (size > MCU_APP_SIZE))
    {
        return FL_EINVAL;
    }
    if(!fl_flash_present(MCU_BUFFER_REGION))
    {
        return FL_ENOTSUP;
    }

    /* 以 flash 里的内容为准再算一遍，防止传输层/驱动出错 */
    st = region_crc32(MCU_BUFFER_REGION, MCU_BUFFER_START_ADDRESS, size, &crc);
    if(st != FL_OK)
    {
        return st;
    }
    if(crc != crc32)
    {
        return FL_ECRC;
    }

    if(fl_info_valid()) 
    {
        rec = *fl_info_get();
    }
    else
    {
        fl_info_default(&rec);
    }
    rec.state           = (uint8_t)FL_IMG_READY;
    rec.stg_base        = MCU_BUFFER_START_ADDRESS;
    rec.stg_size        = size;
    rec.stg_crc32       = crc32;
    rec.load_progress   = 0U;
    return fl_info_commit(&rec);
}

fl_status_t fl_boot_erase_staging(void)
{
    fl_status_t st;

    st = fl_flash_erase(MCU_BUFFER_REGION, MCU_BUFFER_START_ADDRESS, MCU_BUFFER_SIZE);
    if(st != FL_OK)
    {
        return st;
    }
    if(fl_info_valid())
    {
        fl_info_record_t rec = *fl_info_get();
        rec.stg_size = 0U;
        rec.stg_crc32 = 0U;
        rec.load_progress = 0U;
        if(rec.state != (uint8_t)FL_IMG_VALID)
        {
            rec.state = (uint8_t)FL_IMG_EMPTY;
        }
        st = fl_info_commit(&rec);
    }
    return st;
}

fl_status_t fl_boot_factory_reset(void)
{
    fl_status_t st;

    st = fl_info_erase_all();
    if(st != FL_OK)
    {
        return st;
    }
    st = fl_flash_erase(FL_REGION_MCU, MCU_APP_START_ADDRESS, MCU_APP_SIZE);
    if(st != FL_OK)
    {
        return st;
    }
    return fl_flash_erase(MCU_BUFFER_REGION, MCU_BUFFER_START_ADDRESS, MCU_BUFFER_SIZE);
}

const fl_info_record_t *fl_boot_info(void)
{
    return fl_info_get();
}

const char *fl_boot_state_name(uint8_t state)
{
    switch ((fl_img_state_t)state)
    {
    case FL_IMG_EMPTY:       return "EMPTY";
    case FL_IMG_DOWNLOADING: return "DOWNLOADING";
    case FL_IMG_READY:       return "READY";
    case FL_IMG_LOADING:     return "LOADING";
    case FL_IMG_VALID:       return "VALID";
    case FL_IMG_INVALID:     return "INVALID";
    default:                 return "UNKNOWN";
    }
}


