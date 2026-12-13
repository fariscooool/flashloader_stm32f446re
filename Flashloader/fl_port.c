/**
 * @file fl_port.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-12-13
 * 
 * @copyright Copyright (c) 2026
 * 
 */


#include "stm32f4xx_hal.h"
#include "stm32"
#include "fl_port.h"

fl_flash_drv_t fl_drv_t[2];

void fl_port_init(void)
{

}

uint32_t fl_port_tick_ms(void)
{
    return HAL_GetTick();
}

void fl_port_wdg_feed(void)
{

}

int fl_port_uart_getc(uint32_t timeout_ms)
{

}

void fl_port_uart_putc(uint8_t c)
{

}

void fl_port_uart_flush(void)
{

}

void fl_port_system_reset(void)
{

}

void fl_port_jump_to_app(uint32_t app_base)
{

}

const fl_flash_drv_t *fl_port_flash_drv(fl_region_t region)
{

}

