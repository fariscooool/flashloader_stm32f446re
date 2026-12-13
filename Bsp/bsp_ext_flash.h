#ifndef __BSP_EXT_FLASH__
#define __BSP_EXT_FLASH__

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* GD25Q16E (16Mbit / 2MB, SPI NOR Flash) 容量与擦除粒度 */
#define BSP_EF_SIZE                 (2UL * 1024UL * 1024UL)  /* 总容量 2MB */
#define BSP_EF_PAGE_SIZE            256U                     /* 页编程粒度 */
#define BSP_EF_SECTOR_SIZE          4096U                    /* 扇区擦除粒度 */
#define BSP_EF_BLOCK32_SIZE         32768U                   /* 32KB 块擦除粒度 */
#define BSP_EF_BLOCK_SIZE           65536U                   /* 64KB 块擦除粒度 */

/* 期望的 JEDEC ID: GD25Q16E = C8h / 40h / 15h */
#define BSP_EF_JEDEC_MANUFACTURER   0xC8U
#define BSP_EF_JEDEC_MEMORY_TYPE    0x40U
#define BSP_EF_JEDEC_CAPACITY       0x15U

/**
 * @brief  初始化外部 Flash(绑定 SPI2 + PB12 片选,并校验 JEDEC ID)
 * @note   需在 MX_SPI2_Init() / MX_GPIO_Init() 之后调用
 * @retval true 初始化成功且器件型号匹配; false 通信失败或 ID 不匹配
 */
bool bsp_ef_init(void);

/**
 * @brief  读取 JEDEC ID(任意输出指针可为 NULL)
 */
bool bsp_ef_read_id(uint8_t *manufacturer, uint8_t *memory_type, uint8_t *capacity);

/**
 * @brief  返回 bsp_ef_init() 探测到的容量(探测失败时为 0)
 */
uint32_t bsp_ef_get_size(void);

/**
 * @brief  读状态寄存器 1(WIP/WEL/BP0~2/TB/SEC/SRP0)
 */
bool bsp_ef_read_status(uint8_t *status);

/**
 * @brief  写状态寄存器 1(可用来清除/设置块保护位)
 */
bool bsp_ef_write_status(uint8_t status);

/**
 * @brief  忙等待直到 WIP 清零
 * @param  timeout_ms 超时时间(ms)
 * @retval true 器件空闲; false 超时或通信失败
 */
bool bsp_ef_wait_ready(uint32_t timeout_ms);

/**
 * @brief  发送写使能命令(WREN),并确认 WEL 置位
 */
bool bsp_ef_write_enable(void);

/**
 * @brief  任意长度读取,自动分块,不要求地址对齐
 * @param  addr 24bit 地址
 */
bool bsp_ef_read(uint32_t addr, uint8_t *data, size_t len);

/**
 * @brief  页编程(单次不超过 256 字节,且不能跨页)
 * @note   目标区域必须是已擦除的(0xFF)
 */
bool bsp_ef_page_program(uint32_t addr, const uint8_t *data, size_t len);

/**
 * @brief  写入任意长度数据,内部按页拆分
 * @note   不做擦除!目标区域必须已擦除;需要擦除时先调用擦除接口
 */
bool bsp_ef_write(uint32_t addr, const uint8_t *data, size_t len);

/**
 * @brief  擦除 4KB 扇区(addr 会向下对齐到扇区边界)
 */
bool bsp_ef_erase_sector(uint32_t addr);

/**
 * @brief  擦除 32KB 块(addr 会向下对齐到块边界)
 */
bool bsp_ef_erase_block32(uint32_t addr);

/**
 * @brief  擦除 64KB 块(addr 会向下对齐到块边界)
 */
bool bsp_ef_erase_block(uint32_t addr);

/**
 * @brief  擦除覆盖 [addr, addr + len) 的所有扇区
 */
bool bsp_ef_erase_range(uint32_t addr, size_t len);

/**
 * @brief  整片擦除(注意耗时可达数十秒)
 */
bool bsp_ef_erase_chip(void);

/**
 * @brief  进入深度掉电模式(电流最小,但不再响应命令)
 */
bool bsp_ef_deep_power_down(void);

/**
 * @brief  退出深度掉电模式
 */
bool bsp_ef_release_power_down(void);

#ifdef __cplusplus
}
#endif

#endif