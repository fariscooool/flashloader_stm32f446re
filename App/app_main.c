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
#include "LOG.h"
#include "bsp_uart.h"

void app_init(void)
{
    //初始化segger调试打印
    LOG_INIT();  
    log_i("SEGGER_RTT init success"); 
    // bsp层初始化
    bsp_ef_init();          // ext flash初始化
    // bootloader初始化
    fl_proto_init();

}


void app_loop(void)
{
    
}



