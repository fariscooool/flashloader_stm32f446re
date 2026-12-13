/**
 * @file bsp_ext_flash.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-11-29
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include <stdint.h>
#include "bsp_ext_flash.h"
#include "bsp_spi.h"
#include "gpio.h"


extern SPI_HandleTypeDef hspi2;

/*==============================================================================
 * GD25Q16E 命令与状态位
 *============================================================================*/
#define EF_CMD_WRITE_ENABLE        0x06U    /* 写使能 */
#define EF_CMD_WRITE_DISABLE       0x04U    /* 写禁止 */
#define EF_CMD_READ_STATUS1        0x05U    /* 读状态寄存器 1 */
#define EF_CMD_READ_STATUS2        0x35U    /* 读状态寄存器 2 */
#define EF_CMD_WRITE_STATUS        0x01U    /* 写状态寄存器 */
#define EF_CMD_READ_DATA           0x03U    /* 读数据 */
#define EF_CMD_FAST_READ           0x0BU    /* 快速读 */
#define EF_CMD_PAGE_PROGRAM        0x02U    /* 页编程 */
#define EF_CMD_SECTOR_ERASE        0x20U    /* 4KB 扇区擦除 */
#define EF_CMD_BLOCK_ERASE_32K     0x52U    /* 32KB 块擦除 */
#define EF_CMD_BLOCK_ERASE_64K     0xD8U    /* 64KB 块擦除 */
#define EF_CMD_CHIP_ERASE          0xC7U    /* 整片擦除 */
#define EF_CMD_JEDEC_ID            0x9FU    /* 读 JEDEC ID */
#define EF_CMD_RELEASE_POWER_DOWN  0xABU    /* 退出深度掉电 */
#define EF_CMD_DEEP_POWER_DOWN     0xB9U    /* 进入深度掉电 */

#define EF_SR1_WIP                 0x01U    /* 写/擦除进行中 */
#define EF_SR1_WEL                 0x02U    /* 写使能锁存 */

/* 单次 SPI 调用最大字节数,超过则分块传输 */
#define EF_XFER_CHUNK              512U

/* 各操作忙等待超时(ms),取值均大于数据手册的最大值 */
#define EF_TIMEOUT_STATUS          100U
#define EF_TIMEOUT_PROGRAM         10U
#define EF_TIMEOUT_WRITE_STATUS    50U
#define EF_TIMEOUT_SECTOR_ERASE    1000U
#define EF_TIMEOUT_BLOCK32_ERASE   2000U
#define EF_TIMEOUT_BLOCK_ERASE     3000U
#define EF_TIMEOUT_CHIP_ERASE      120000U

/*==============================================================================
 * 局部变量
 *============================================================================*/

static uint32_t s_ef_size;  /* 探测到的容量,0 表示未初始化或探测失败 */

/*==============================================================================
 * 内部函数
 *============================================================================*/

static bool ef_range_valid(uint32_t addr, size_t len)
{
    if ((s_ef_size == 0U) || (len == 0U) || (addr >= s_ef_size))
    {
        return false;
    }

    return ((size_t)len <= (size_t)(s_ef_size - addr));
}

/* 一次完整事务:拉低 CS -> 发送 -> 释放 CS */
static bool ef_send_cmd(const uint8_t *cmd, size_t len)
{
    bsp_spi_cs_select();
    bool ok = bsp_spi_write(cmd, len);
    bsp_spi_cs_deselect();

    return ok;
}

/* 发送 1 字节命令 + 24bit 地址 */
static bool ef_send_cmd_addr(uint8_t cmd, uint32_t addr)
{
    uint8_t buf[4];

    buf[0] = cmd;
    buf[1] = (uint8_t)(addr >> 16);
    buf[2] = (uint8_t)(addr >> 8);
    buf[3] = (uint8_t)addr;

    return ef_send_cmd(buf, sizeof(buf));
}

/* 擦除类命令:写使能 -> 命令+地址 -> 等待完成 */
static bool ef_erase(uint8_t cmd, uint32_t addr, uint32_t timeout_ms)
{
    if (!bsp_ef_write_enable())
    {
        return false;
    }

    if (!ef_send_cmd_addr(cmd, addr))
    {
        return false;
    }

    return bsp_ef_wait_ready(timeout_ms);
}

/*==============================================================================
 * 对外接口
 *============================================================================*/

bool bsp_ef_init(void)
{
    uint8_t manufacturer;
    uint8_t memory_type;
    uint8_t capacity;

    bsp_spi_init(&hspi2, GPIOB, GPIO_PIN_12);

    s_ef_size = 0U;

    /* 器件可能处于深度掉电状态,先发释放命令(正常上电时该命令同样安全) */
    if (!bsp_ef_release_power_down())
    {
        return false;
    }

    if (!bsp_ef_read_id(&manufacturer, &memory_type, &capacity))
    {
        return false;
    }

    if ((manufacturer != BSP_EF_JEDEC_MANUFACTURER) ||
        (memory_type != BSP_EF_JEDEC_MEMORY_TYPE) ||
        (capacity != BSP_EF_JEDEC_CAPACITY))
    {
        return false;
    }

    /* 容量代码 n 表示 2^n 字节 */
    s_ef_size = (capacity < 32U) ? (1UL << capacity) : 0U;
    if (s_ef_size > BSP_EF_SIZE)
    {
        s_ef_size = BSP_EF_SIZE;
    }

    /* 上电/复位期间器件不响应命令,这里等它空闲 */
    return bsp_ef_wait_ready(EF_TIMEOUT_STATUS);
}

uint32_t bsp_ef_get_size(void)
{
    return s_ef_size;
}

bool bsp_ef_read_id(uint8_t *manufacturer, uint8_t *memory_type, uint8_t *capacity)
{
    uint8_t cmd = EF_CMD_JEDEC_ID;
    uint8_t id[3] = {0U};

    bsp_spi_cs_select();
    bool ok = bsp_spi_write(&cmd, 1U) && bsp_spi_read(id, sizeof(id));
    bsp_spi_cs_deselect();

    if (!ok)
    {
        return false;
    }

    if (manufacturer != NULL)
    {
        *manufacturer = id[0];
    }
    if (memory_type != NULL)
    {
        *memory_type = id[1];
    }
    if (capacity != NULL)
    {
        *capacity = id[2];
    }

    return true;
}

bool bsp_ef_read_status(uint8_t *status)
{
    uint8_t cmd = EF_CMD_READ_STATUS1;

    if (status == NULL)
    {
        return false;
    }

    bsp_spi_cs_select();
    bool ok = bsp_spi_write(&cmd, 1U) && bsp_spi_read(status, 1U);
    bsp_spi_cs_deselect();

    return ok;
}

bool bsp_ef_write_status(uint8_t status)
{
    uint8_t buf[2] = {EF_CMD_WRITE_STATUS, status};

    if (!bsp_ef_write_enable())
    {
        return false;
    }

    if (!ef_send_cmd(buf, sizeof(buf)))
    {
        return false;
    }

    return bsp_ef_wait_ready(EF_TIMEOUT_WRITE_STATUS);
}

bool bsp_ef_wait_ready(uint32_t timeout_ms)
{
    uint32_t start = HAL_GetTick();
    uint8_t status;

    for (;;)
    {
        if (!bsp_ef_read_status(&status))
        {
            return false;
        }

        if ((status & EF_SR1_WIP) == 0U)
        {
            return true;
        }

        if ((HAL_GetTick() - start) >= timeout_ms)
        {
            return false;
        }

        HAL_Delay(1U);
    }
}

bool bsp_ef_write_enable(void)
{
    uint8_t cmd = EF_CMD_WRITE_ENABLE;
    uint8_t status;

    if (!ef_send_cmd(&cmd, 1U))
    {
        return false;
    }

    /* 确认 WEL 已置位,避免写保护/器件忙导致的静默失败 */
    if (!bsp_ef_read_status(&status))
    {
        return false;
    }

    return ((status & EF_SR1_WEL) != 0U);
}

bool bsp_ef_read(uint32_t addr, uint8_t *data, size_t len)
{
    if ((data == NULL) || !ef_range_valid(addr, len))
    {
        return false;
    }

    uint8_t hdr[4];

    hdr[0] = EF_CMD_READ_DATA;
    hdr[1] = (uint8_t)(addr >> 16);
    hdr[2] = (uint8_t)(addr >> 8);
    hdr[3] = (uint8_t)addr;

    /* 命令+地址+数据必须在同一次片选内完成 */
    bsp_spi_cs_select();
    bool ok = bsp_spi_write(hdr, sizeof(hdr));

    while (ok && (len > 0U))
    {
        size_t chunk = (len > EF_XFER_CHUNK) ? EF_XFER_CHUNK : len;

        ok = bsp_spi_read(data, chunk);
        data += chunk;
        len -= chunk;
    }

    bsp_spi_cs_deselect();

    return ok;
}

bool bsp_ef_page_program(uint32_t addr, const uint8_t *data, size_t len)
{
    if ((data == NULL) || (len == 0U) || (len > BSP_EF_PAGE_SIZE) || !ef_range_valid(addr, len))
    {
        return false;
    }

    /* 单次页编程不能跨页,跨页时地址会回卷覆盖页首数据 */
    if (((addr / BSP_EF_PAGE_SIZE) != ((addr + (uint32_t)len - 1U) / BSP_EF_PAGE_SIZE)))
    {
        return false;
    }

    if (!bsp_ef_write_enable())
    {
        return false;
    }

    uint8_t hdr[4];

    hdr[0] = EF_CMD_PAGE_PROGRAM;
    hdr[1] = (uint8_t)(addr >> 16);
    hdr[2] = (uint8_t)(addr >> 8);
    hdr[3] = (uint8_t)addr;

    bsp_spi_cs_select();
    bool ok = bsp_spi_write(hdr, sizeof(hdr)) && bsp_spi_write(data, len);
    bsp_spi_cs_deselect();

    if (!ok)
    {
        return false;
    }

    return bsp_ef_wait_ready(EF_TIMEOUT_PROGRAM);
}

bool bsp_ef_write(uint32_t addr, const uint8_t *data, size_t len)
{
    if ((data == NULL) || !ef_range_valid(addr, len))
    {
        return false;
    }

    while (len > 0U)
    {
        /* 本页剩余空间,避免一次页编程跨页 */
        size_t page_remain = BSP_EF_PAGE_SIZE - (addr % BSP_EF_PAGE_SIZE);
        size_t chunk = (len > page_remain) ? page_remain : len;

        if (!bsp_ef_page_program(addr, data, chunk))
        {
            return false;
        }

        addr += (uint32_t)chunk;
        data += chunk;
        len -= chunk;
    }

    return true;
}

bool bsp_ef_erase_sector(uint32_t addr)
{
    if (!ef_range_valid(addr & ~(uint32_t)(BSP_EF_SECTOR_SIZE - 1U), 1U))
    {
        return false;
    }

    return ef_erase(EF_CMD_SECTOR_ERASE, addr & ~(uint32_t)(BSP_EF_SECTOR_SIZE - 1U), EF_TIMEOUT_SECTOR_ERASE);
}

bool bsp_ef_erase_block32(uint32_t addr)
{
    if (!ef_range_valid(addr & ~(uint32_t)(BSP_EF_BLOCK32_SIZE - 1U), 1U))
    {
        return false;
    }

    return ef_erase(EF_CMD_BLOCK_ERASE_32K, addr & ~(uint32_t)(BSP_EF_BLOCK32_SIZE - 1U), EF_TIMEOUT_BLOCK32_ERASE);
}

bool bsp_ef_erase_block(uint32_t addr)
{
    if (!ef_range_valid(addr & ~(uint32_t)(BSP_EF_BLOCK_SIZE - 1U), 1U))
    {
        return false;
    }

    return ef_erase(EF_CMD_BLOCK_ERASE_64K, addr & ~(uint32_t)(BSP_EF_BLOCK_SIZE - 1U), EF_TIMEOUT_BLOCK_ERASE);
}

bool bsp_ef_erase_range(uint32_t addr, size_t len)
{
    if (!ef_range_valid(addr, len))
    {
        return false;
    }

    uint32_t first = addr & ~(uint32_t)(BSP_EF_SECTOR_SIZE - 1U);
    uint32_t last = (addr + (uint32_t)len - 1U) & ~(uint32_t)(BSP_EF_SECTOR_SIZE - 1U);

    for (uint32_t cur = first;; cur += BSP_EF_SECTOR_SIZE)
    {
        if (!bsp_ef_erase_sector(cur))
        {
            return false;
        }

        if (cur >= last)
        {
            break;
        }
    }

    return true;
}

bool bsp_ef_erase_chip(void)
{
    uint8_t cmd = EF_CMD_CHIP_ERASE;

    if (!bsp_ef_write_enable())
    {
        return false;
    }

    if (!ef_send_cmd(&cmd, 1U))
    {
        return false;
    }

    return bsp_ef_wait_ready(EF_TIMEOUT_CHIP_ERASE);
}

bool bsp_ef_deep_power_down(void)
{
    uint8_t cmd = EF_CMD_DEEP_POWER_DOWN;

    if (!ef_send_cmd(&cmd, 1U))
    {
        return false;
    }

    HAL_Delay(1U);  /* tDP */

    return true;
}

bool bsp_ef_release_power_down(void)
{
    uint8_t cmd = EF_CMD_RELEASE_POWER_DOWN;

    if (!ef_send_cmd(&cmd, 1U))
    {
        return false;
    }

    HAL_Delay(1U);  /* tRES1,器件就绪前不响应其它命令 */

    return true;
}

