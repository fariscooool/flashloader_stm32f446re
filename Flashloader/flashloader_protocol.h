#ifndef __FLASHLOADER_PROTOCOL_H__
#define __FLASHLOADER_PROTOCOL_H__

#include <stdint.h>

/**
 * @brief 注册回调 打印banner
 * 
 */
void fl_proto_init(void);

/**
 * @brief   上电启动窗口：在 window_ms 内收到任意字符则返回 1（留在 bootloader），
 *          否则返回 0（继续尝试启动 app）。
 * 
 * @param window_ms 
 */
void fl_proto_boot_window(uint32_t window_ms);

/**
 * @brief 串口菜单主循环
 * 
 */
void fl_proto_run(void);

#endif