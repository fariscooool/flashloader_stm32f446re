#ifndef __BSP_UART_H__
#define __BSP_UART_H__

#include <stdint.h>
#include <stddef.h>


/**
 * @brief 初始化并启动循环 DMA 接收。接收错误后可再次调用，原有缓冲数据会被清空。
 * DMA 中断需在半个接收缓冲区填满前得到处理，否则数据可能被 DMA 覆盖。
 * @return 1 成功，0 失败
 */
int bsp_uart_init(void);

/**
 * @brief 写数据
 * 
 * @param data 
 * @param len 
 * @param timeout 
 * @return int 
 */
int bsp_uart_write_bytes(uint8_t *data, size_t len, uint32_t timeout);

/**
 * @brief 从环形缓冲区读取数据，长度不足时不读取
 * 
 * @param data 
 * @param len 
 * @return 1 成功，0 失败
 */
int bsp_uart_read_bytes(uint8_t *data, size_t len);

/**
 * @brief 获取当前环形缓冲区内数据长度
 * 
 * @return uint32_t 
 */
uint32_t bsp_uart_available(void);

/**
 * @brief 清空所有接收缓存
 * 
 */
void bsp_uart_flush(void);

/**
 * @brief 获取接收环形缓冲区覆盖的字节数；缓冲区满时覆盖最旧数据
 */
uint32_t bsp_uart_rx_overflow_count(void);

/**
 * @brief 获取 HAL UART 错误标志；发生错误后检查并重新初始化接收
 */
uint32_t bsp_uart_rx_errors(void);

#endif