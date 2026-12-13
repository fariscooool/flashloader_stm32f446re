/**
 * @file fl_flash.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 主要提供Flash操作
 * @version 0.1
 * @date 2026-12-05
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include "fl_flash.h"
#include "fl_port.h"
#include "config.h"

static const fl_flash_drv_t *s_drv[2] = {NULL, NULL};

fl_status_t fl_flash_init(void)
{
    fl_status_t st = FL_OK;

    s_drv[FL_REGION_MCU] = fl_port_flash_drv(FL_REGION_MCU);
    if(s_drv[FL_REGION_MCU] == NULL)
    {
        return FL_ENOTSUP;
    }
    if(s_drv[FL_REGION_MCU]->init != NULL)
    {
        st = s_drv[FL_REGION_MCU]->init();
        if(st != FL_OK)
        {
            return st;
        }
    }

    s_drv[FL_REGION_EXT] = fl_port_flash_drv(FL_REGION_EXT);
    if((s_drv[FL_REGION_EXT] != NULL) && s_drv[FL_REGION_EXT]->init != NULL)
    {
        st = s_drv[FL_REGION_EXT]->init();
        if(st != FL_OK)
        {
            if(!FL_USE_EXT_FLASH)
            {
                s_drv[FL_REGION_EXT] = NULL;
                st = FL_OK;
            }
            else
            {
                return st;
            }
        }
    }
    if((s_drv[FL_REGION_EXT] == NULL) && FL_USE_EXT_FLASH == 1)
    {
        return FL_EINVAL;
    }

    return st;
}

const fl_flash_drv_t *fl_flash_drv(fl_region_t region)
{
    if((uint32_t)region >= (uint32_t)FL_ARRAY_SIZE(s_drv)){
        return NULL;
    }
    return s_drv[region];
}

int fl_flash_present(fl_region_t region)
{
    const fl_flash_drv_t *drv = fl_flash_drv(region);
    return ((drv != NULL) && (drv->size != 0) && (drv->read != NULL));
}

fl_status_t fl_flash_range_ok(fl_region_t region, uint32_t addr, uint32_t len)
{
    const fl_flash_drv_t *drv = fl_flash_drv(region);
    uint32_t              end;

    /* 短路求值：drv 为 NULL 时不能解引用 drv->size */
    if((drv == NULL) || (drv->size == 0U))
    {
        return FL_ENOTSUP;
    }

    end = drv->start + drv->size;

    if((addr < drv->start) || (addr >= end))
    {
        return FL_EINVAL;
    }
    /* 用减法判断，避免 addr + len 溢出后绕过检查 */
    if(len > (end - addr))
    {
        return FL_EINVAL;
    }

    return FL_OK;
}

fl_status_t fl_flash_read(fl_region_t region, uint32_t addr, void *buf, uint32_t len)
{
    const fl_flash_drv_t *drv = fl_flash_drv(region);
    if(drv == NULL) 
    {
        return FL_EINVAL;
    }

    fl_status_t st;

    if(len == 0)
    {
        return FL_OK;
    }

    st = fl_flash_range_ok(region, addr, len);
    if(st != FL_OK)
    {
        return st;
    }

    if(drv->read == NULL)
    {   
        return FL_ENOTSUP;
    }

    return drv->read(addr, buf, len);
}

fl_status_t fl_flash_write(fl_region_t region, uint32_t addr, const void *buf, uint32_t len)
{
    const fl_flash_drv_t *drv = fl_flash_drv(region);
    if(drv == NULL)
    {
        return FL_EINVAL;
    }

    fl_status_t st;
    if(len == 0U)
    {
        return FL_OK;
    }

    st = fl_flash_range_ok(region, addr, len);
    if(st != FL_OK)
    {
        return st;
    }

    if(drv->write == NULL)
    {
        return FL_ENOTSUP;
    }

    return drv->write(addr, buf, len);
}

uint32_t fl_flash_erase_size(fl_region_t region, uint32_t addr)
{
    const fl_flash_drv_t *drv = fl_flash_drv(region);
    if((drv == NULL) || (drv->erase_size == NULL))
    {
        return 0;
    }
    
    uint32_t size = drv->erase_size(addr);

    return size;
}

fl_status_t fl_flash_erase(fl_region_t region, uint32_t addr, uint32_t len)
{
    const fl_flash_drv_t *drv = fl_flash_drv(region);
    fl_status_t st;
    uint32_t unit = 0;

    if((drv == NULL) || (drv->erase == NULL))
    {
        return FL_ENOTSUP;
    }

    if(len == 0U)
    {
        return FL_OK;
    }

    st = fl_flash_range_ok(region, addr, len);
    if(st != FL_OK){
        return st;
    }

    /* 先校验整段由整数个擦除单位组成，避免擦掉一页后才发现参数非法 */
    {
        uint32_t probe = addr;
        uint32_t left  = len;

        while (left > 0U)
        {
            unit = fl_flash_erase_size(region, probe);
            if((unit == 0U) || ((probe % unit) != 0U) || (left < unit))
            {
                return FL_EINVAL;
            }
            probe += unit;
            left  -= unit;
        }
    }

    while (len > 0U)
    {
        unit = fl_flash_erase_size(region, addr);
        st = drv->erase(addr, unit);
        if(st != FL_OK)
        {
            return st;
        }
        /*feed watchdog.*/
        /* ADD_DRIVER_HERE */
        // fl_port_wdg_feed();
        addr += unit;
        len -= unit;
    }
    return FL_OK;
}




