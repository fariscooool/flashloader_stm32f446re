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
#include "app_flashloader.h"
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
    log_i("Init finish.");
    
}


void app_loop(void)
{
    fl_status_t st = FL_OK;

    st = fl_boot_init();
    if(st == FL_OK)
    {
        // 检查暂存区状态，是否需要将数据搬运到APP区(Info Page stat == READY or LOADING)
        if(fl_boot_update_pending())
        {
            // 继续执行搬运，成功后转状态"VALID"。
            st = fl_boot_apply_update();
        }

    }//1. FL_OK 2. FL_ENOIMG 3.ERROR
    if(fl_boot_app_callable() && !fl_proto_boot_window(5000U))
    {
        fl_boot_jump();
    }

    fl_proto_run();
}



