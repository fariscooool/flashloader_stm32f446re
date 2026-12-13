/**
 * @file app_main.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-12-13
 * 
 * @copyright Copyright (c) 2026
 * 
 */


#include "flashloader_protocol.h"
#include "fl_port.h"
#include "bsp_ext_flash.h"
#include "bsp_config.h"

void app_init(void)
{
    // bsp层初始化
    bsp_ef_init();
    // bootloader初始化

}


void app_loop(void)
{
    
}



