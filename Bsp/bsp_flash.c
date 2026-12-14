/**
 * @file bsp_flash.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief STM32F446RE 内部 Flash 驱动
 * @version 0.1
 * @date 2026-12-13
 *
 * @copyright Copyright (c) 2026
 *
 */

#include <string.h>

#include "stm32f4xx_hal.h"

#include "bsp_flash.h"

/*==============================================================================
 * 参数与内部定义
 *============================================================================*/

/* 每次操作前后需要清理的错误标志 */
#define BSP_FLASH_ERR_FLAGS     (FLASH_FLAG_EOP    | FLASH_FLAG_OPERR  | \
                                 FLASH_FLAG_WRPERR | FLASH_FLAG_PGAERR | \
                                 FLASH_FLAG_PGPERR | FLASH_FLAG_PGSERR)

#define BSP_FLASH_KB_TO_BYTES(kb)   ((kb) * 1024UL)

typedef struct
{
    uint32_t start;
    uint32_t size;
} bsp_flash_sector_t;

/* 表下标即 STM32 的扇区号（FLASH_SECTOR_n） */
static const bsp_flash_sector_t s_sectors[BSP_FLASH_SECTOR_COUNT] =
{
    {0x08000000UL, 0x00004000UL},   /* 扇区 0：16 KB */
    {0x08004000UL, 0x00004000UL},   /* 扇区 1：16 KB */
    {0x08008000UL, 0x00004000UL},   /* 扇区 2：16 KB */
    {0x0800C000UL, 0x00004000UL},   /* 扇区 3：16 KB */
    {0x08010000UL, 0x00010000UL},   /* 扇区 4：64 KB */
    {0x08020000UL, 0x00020000UL},   /* 扇区 5：128 KB */
    {0x08040000UL, 0x00020000UL},   /* 扇区 6：128 KB */
    {0x08060000UL, 0x00020000UL}    /* 扇区 7：128 KB */
};

FL_STATIC_ASSERT((BSP_FLASH_SIZE == (4UL * 0x00004000UL + 0x00010000UL + 3UL * 0x00020000UL)),
                 "BSP_FLASH_SIZE does not match the sector table");

/* 运行期可访问的容量，初始化时按芯片 FLASH_SIZE 寄存器裁剪 */
static uint32_t s_size = BSP_FLASH_SIZE;

static fl_flash_drv_t s_drv =
{
    .start      = BSP_FLASH_BASE_ADDR,
    .size       = BSP_FLASH_SIZE,
    .init       = bsp_flash_init,
    .read       = bsp_flash_read,
    .write      = bsp_flash_write,
    .erase      = bsp_flash_erase,
    .erase_size = bsp_flash_erase_size,
};

/*==============================================================================
 * 内部函数
 *============================================================================*/

static fl_status_t hal_to_fl(HAL_StatusTypeDef status)
{
    switch (status)
    {
    case HAL_OK:      return FL_OK;
    case HAL_BUSY:    return FL_EBUSY;
    case HAL_TIMEOUT: return FL_ETIMEOUT;
    default:          return FL_EIO;
    }
}

/* 判断 [addr, addr+len) 是否落在内部 Flash 内，用减法避免加法溢出 */
static fl_status_t flash_range_check(uint32_t addr, uint32_t len)
{
    uint32_t offset;

    if ((addr < BSP_FLASH_BASE_ADDR) || (addr >= (BSP_FLASH_BASE_ADDR + s_size)))
    {
        return FL_EINVAL;
    }

    offset = addr - BSP_FLASH_BASE_ADDR;
    if (len > (s_size - offset))
    {
        return FL_EINVAL;
    }

    return FL_OK;
}

/* 返回包含 addr 的扇区号，越界返回 -1 */
static int sector_index(uint32_t addr)
{
    uint32_t i;

    for (i = 0U; i < BSP_FLASH_SECTOR_COUNT; i++)
    {
        if ((addr >= s_sectors[i].start) && (addr < (s_sectors[i].start + s_sectors[i].size)))
        {
            return (int)i;
        }
    }

    return -1;
}

/*==============================================================================
 * 对外接口
 *============================================================================*/

fl_status_t bsp_flash_init(void)
{
    uint32_t          kb;
    HAL_StatusTypeDef status;

    /* 清掉上一次运行（或异常复位）留下的错误标志，避免首笔操作被误判 */
    __HAL_FLASH_CLEAR_FLAG(BSP_FLASH_ERR_FLAGS);

    /* FLASH_SIZE 寄存器以 KB 为单位；读不到有效值时退回额定容量 */
    kb = (uint32_t)(*(volatile uint16_t *)FLASHSIZE_BASE);
    if ((kb >= 16UL) && (kb <= (BSP_FLASH_SIZE / 1024UL)))
    {
        s_size = BSP_FLASH_KB_TO_BYTES(kb);
    }
    else
    {
        s_size = BSP_FLASH_SIZE;
    }
    s_drv.size = s_size;

    /* 读操作不需要解锁，这里只验证解锁/上锁通路是否可用 */
    status = HAL_FLASH_Unlock();
    if (status == HAL_OK)
    {
        status = HAL_FLASH_Lock();
    }

    return hal_to_fl(status);
}

fl_status_t bsp_flash_read(uint32_t addr, void *buf, uint32_t len)
{
    fl_status_t st;

    if (buf == NULL)
    {
        return FL_EINVAL;
    }
    if (len == 0U)
    {
        return FL_OK;
    }

    st = flash_range_check(addr, len);
    if (st != FL_OK)
    {
        return st;
    }

    memcpy(buf, (const void *)addr, len);

    return FL_OK;
}

fl_status_t bsp_flash_write(uint32_t addr, const void *buf, uint32_t len)
{
    const uint8_t *src = (const uint8_t *)buf;
    uint32_t       start = addr;
    uint32_t       total = len;
    fl_status_t    st;

    if (buf == NULL)
    {
        return FL_EINVAL;
    }
    if (len == 0U)
    {
        return FL_OK;
    }

    st = flash_range_check(addr, len);
    if (st != FL_OK)
    {
        return st;
    }

    if (HAL_FLASH_Unlock() != HAL_OK)
    {
        return FL_EBUSY;
    }

    st = FL_OK;

    /* 头部未对齐部分按字节编程 */
    while ((st == FL_OK) && (len > 0U) && ((addr & 0x03UL) != 0UL))
    {
        st = hal_to_fl(HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE, addr, (uint64_t)(*src)));
        if (st == FL_OK)
        {
            addr++;
            src++;
            len--;
        }
    }

    /* 对齐部分按字编程，比逐字节快得多 */
    while ((st == FL_OK) && (len >= 4U))
    {
        uint32_t word;

        memcpy(&word, src, sizeof(word));
        st = hal_to_fl(HAL_FLASH_Program(FLASH_TYPEPROGRAM_WORD, addr, (uint64_t)word));
        if (st == FL_OK)
        {
            addr += 4U;
            src  += 4U;
            len  -= 4U;
        }
    }

    /* 尾部剩余部分按字节编程 */
    while ((st == FL_OK) && (len > 0U))
    {
        st = hal_to_fl(HAL_FLASH_Program(FLASH_TYPEPROGRAM_BYTE, addr, (uint64_t)(*src)));
        if (st == FL_OK)
        {
            addr++;
            src++;
            len--;
        }
    }

    (void)HAL_FLASH_Lock();

    if (st != FL_OK)
    {
        return st;
    }

    /* 回读校验：目标未擦除、写保护或编程失败都会在这里暴露 */
    FLASH_FlushCaches();
    if (memcmp((const void *)start, buf, total) != 0)
    {
        return FL_EIO;
    }

    return FL_OK;
}

fl_status_t bsp_flash_erase(uint32_t addr, uint32_t len)
{
    FLASH_EraseInitTypeDef init;
    uint32_t               sector_error = 0U;
    fl_status_t            st;
    int                    first;
    int                    last;
    int                    i;

    if (len == 0U)
    {
        return FL_OK;
    }

    st = flash_range_check(addr, len);
    if (st != FL_OK)
    {
        return st;
    }

    first = sector_index(addr);
    last  = sector_index(addr + len - 1U);
    if ((first < 0) || (last < 0))
    {
        return FL_EINVAL;
    }
    /* 只接受整扇区，避免悄悄多擦（例如把 InfoPage 或 APP 的相邻扇区带掉） */
    if ((s_sectors[first].start != addr) ||
        ((s_sectors[last].start + s_sectors[last].size) != (addr + len)))
    {
        return FL_EINVAL;
    }

    if (HAL_FLASH_Unlock() != HAL_OK)
    {
        return FL_EBUSY;
    }

    st = FL_OK;
    for (i = first; i <= last; i++)
    {
        init.TypeErase    = FLASH_TYPEERASE_SECTORS;
        init.Banks        = FLASH_BANK_1;
        init.Sector       = (uint32_t)i;    /* 表下标即扇区号 */
        init.NbSectors    = 1U;
        init.VoltageRange = FLASH_VOLTAGE_RANGE_3;  /* 2.7V ~ 3.6V，x32 并行 */

        st = hal_to_fl(HAL_FLASHEx_Erase(&init, &sector_error));
        if (st != FL_OK)
        {
            break;
        }
    }

    (void)HAL_FLASH_Lock();

    return st;
}

uint32_t bsp_flash_erase_size(uint32_t addr)
{
    int idx = sector_index(addr);

    return (idx < 0) ? 0U : s_sectors[idx].size;
}

uint32_t bsp_flash_get_size(void)
{
    return s_size;
}

const fl_flash_drv_t *bsp_flash_drv(void)
{
    return &s_drv;
}
