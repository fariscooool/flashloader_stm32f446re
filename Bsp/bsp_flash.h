/**
 * @file bsp_flash.h
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief STM32F446RE 内部 Flash 驱动，向 fl_flash 层提供标准的读写擦接口
 * @version 0.1
 * @date 2026-12-13
 *
 * @copyright Copyright (c) 2026
 *
 * 集成方式（移植层 fl_port.c 中直接返回本驱动即可）：
 *
 *     const fl_flash_drv_t *fl_port_flash_drv(fl_region_t region)
 *     {
 *         return (region == FL_REGION_MCU) ? bsp_flash_drv() : NULL;
 *     }
 *
 * 驱动覆盖整片内部 Flash（0x0800_0000 ~ 0x0807_FFFF），范围检查由 fl_flash
 * 完成；Flashloader 自身扇区的保护属于分区策略，不在驱动内做。
 */

#ifndef __BSP_FLASH_H__
#define __BSP_FLASH_H__

#include <stdint.h>
#include <stddef.h>

#include "fl_type.h"
#include "fl_flash.h"

#ifdef __cplusplus
extern "C" {
#endif

/*------------------------------------------------------------------------------
 * 器件参数：STM32F446RE 512 KB 单 Bank
 * 扇区 0~3：16 KB，扇区 4：64 KB，扇区 5~7：128 KB
 *----------------------------------------------------------------------------*/
#define BSP_FLASH_BASE_ADDR         0x08000000UL
#define BSP_FLASH_SIZE              0x00080000UL
#define BSP_FLASH_END_ADDR          (BSP_FLASH_BASE_ADDR + BSP_FLASH_SIZE)
#define BSP_FLASH_SECTOR_COUNT      8U
#define BSP_FLASH_MIN_ERASE_SIZE    0x00004000UL    /*!< 最小擦除单位：16 KB */

/**
 * @brief  初始化内部 Flash 驱动（清错误标志、探测容量、验证解锁通路）
 * @retval FL_OK 成功；其它为错误码
 */
fl_status_t bsp_flash_init(void);

/**
 * @brief  读取数据，不要求地址/长度对齐
 * @param  addr 目标地址（必须落在内部 Flash 范围内）
 * @param  buf  数据输出
 * @param  len  数据长度
 */
fl_status_t bsp_flash_read(uint32_t addr, void *buf, uint32_t len);

/**
 * @brief  写入数据，不要求地址/长度对齐
 * @note   目标区域必须已擦除（NOR Flash 只能 1 -> 0）。函数内部非对齐的前后
 *         部分按字节编程、对齐部分按字编程，写完后回读校验。
 * @param  addr 目标地址
 * @param  buf  待写数据
 * @param  len  数据长度
 */
fl_status_t bsp_flash_write(uint32_t addr, const void *buf, uint32_t len);

/**
 * @brief  擦除整扇区
 * @note   addr 必须是扇区起始地址，且 [addr, addr+len) 必须由整数个扇区组成，
 *         不做隐式的向上/向下对齐，避免误擦相邻扇区。
 * @param  addr 起始地址
 * @param  len  擦除长度
 */
fl_status_t bsp_flash_erase(uint32_t addr, uint32_t len);

/**
 * @brief  返回包含 addr 的扇区大小（即该地址的最小擦除单位）
 * @retval 0 表示 addr 不在内部 Flash 范围内
 */
uint32_t bsp_flash_erase_size(uint32_t addr);

/**
 * @brief  返回运行期可访问的内部 Flash 容量（初始化后按芯片实际情况裁剪）
 */
uint32_t bsp_flash_get_size(void);

/**
 * @brief  返回 fl_flash 层使用的驱动描述符
 */
const fl_flash_drv_t *bsp_flash_drv(void);

#ifdef __cplusplus
}
#endif

#endif