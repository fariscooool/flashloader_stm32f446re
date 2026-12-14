#ifndef __FL_PORT_H__
#define __FL_PORT_H__

#include "fl_type.h"
#include "fl_flash.h"
#include "config.h"

/*
 * ── 移植层（唯一需要按 MCU 修改的地方）────────────────────────────────────
 * port/fl_port_template.c 是一个可直接照抄改写的骨架。
 * 单元测试用 test/fl_port_host.c 提供 PC 上的实现。
 * 头文件保持纯 C，无任何厂商 SDK 依赖。
 */

/** 上电初始化（时钟、GPIO、UART、看门狗、外部 flash 驱动初始化等） */
void fl_port_init(void);


/** 毫秒节拍，仅用于超时判断，允许溢出回绕 */
uint32_t fl_port_tick_ms(void);

/* 喂狗 */
void fl_port_wdg_feed(void);

/** 串口：返回接收到的字节 0~255；超时返回 -1 */
int fl_port_uart_getc(uint32_t timeout_ms);

/* 串口 发送一个字节 */
void fl_port_uart_putc(uint8_t c);
/* 串口 丢弃接收缓冲 */
void fl_port_uart_flush(void);

/* 系统复位（不复位 RAM，用于进 bootloader 或复位重试） */
void fl_port_system_reset(void);

/* 必须从特权线程模式调用且中断未屏蔽；跳转失败进入 Error_Handler，不返回。
 * IWDG 无法关闭，APP 必须及时喂狗。APP 必须链接到 app_base 并保持 VTOR 指向自身。 */
void fl_port_jump_to_app(uint32_t app_base);

/**
 * 返回某个存储区域的 flash 驱动；返回 NULL 表示该区域不存在。
 * MCU 区域必须实现；外部 flash 区域在 FL_USE_EXT_FLASH=0 时不会被访问。
 */
const fl_flash_drv_t *fl_port_flash_drv(fl_region_t region);


#endif


