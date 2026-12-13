#ifndef __BSP_SPI__
#define __BSP_SPI__

#include <stddef.h>
#include "stdbool.h"
#include "stdint.h"
#include "stm32f4xx_hal.h"

#ifdef __cplusplus
extern "C" {
#endif

void bsp_spi_init(SPI_HandleTypeDef *spi, GPIO_TypeDef *cs_port, uint16_t cs_pin);

/* 片选手动控制:用于“一次事务包含多段数据”的器件(如 SPI Flash 的
 * 命令 + 24bit 地址 + 数据 必须让 CS 一直保持有效)。
 * 用法: bsp_spi_cs_select(); bsp_spi_write(...); bsp_spi_read(...); bsp_spi_cs_deselect(); */
void bsp_spi_cs_select(void);

void bsp_spi_cs_deselect(void);

/* 以下三个接口不操作片选,只在 select/deselect 之间使用 */
bool bsp_spi_write(const uint8_t *data, size_t len);

bool bsp_spi_read(uint8_t *data, size_t len);

bool bsp_spi_transfer(const uint8_t *tdata, uint8_t *rdata, size_t len);

#ifdef __cplusplus    
}
#endif

#endif