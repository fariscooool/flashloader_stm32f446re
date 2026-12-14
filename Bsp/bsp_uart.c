/**
 * @file bsp_uart.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-12-13
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include "bsp_uart.h"
#include <string.h>
#include "bsp_config.h"


#define UART_RING_BUFFER_SIZE       4096
#define UART_RX_BUFFER_SIZE         (UART_RING_BUFFER_SIZE / 2)

static volatile uint16_t head = 0;
static volatile uint16_t tail = 0;
static volatile uint32_t total_data = 0;
static volatile uint32_t recover_size = 0;
static volatile uint32_t rx_errors = 0;
static uint16_t rx_position = 0;
static uint8_t  s_buff[UART_RING_BUFFER_SIZE];
static uint8_t  s_rx_buff[UART_RX_BUFFER_SIZE];

static void ring_buff_init(void)
{
    head         = 0;
    tail         = 0;
    total_data   = 0;
    recover_size = 0;
    rx_errors    = 0;
    rx_position  = 0;
}

static void ring_buff_push(uint8_t data)
{
    if(total_data == UART_RING_BUFFER_SIZE)
    {
        s_buff[head] = data;
        head = (head + 1) % UART_RING_BUFFER_SIZE;
        tail = head;
        recover_size++;
        return;
    }

    s_buff[head] = data;
    head = (head + 1) % UART_RING_BUFFER_SIZE;
    total_data++;
}

static void ring_buffer_flush(void)
{
    
    ring_buff_init();
    memset(s_buff, 0, sizeof(s_buff));
    memset(s_rx_buff, 0, sizeof(s_rx_buff));
}

int bsp_uart_init(void)
{
    if(huart1.RxState != HAL_UART_STATE_READY)
    {
        return 0;
    }

    ring_buff_init();
    return HAL_UARTEx_ReceiveToIdle_DMA(&huart1, s_rx_buff, sizeof(s_rx_buff)) == HAL_OK;
}

int bsp_uart_write_bytes(uint8_t *data, size_t len, uint32_t timeout)
{
    if(data == NULL)
    {
        return 0;
    }

    if(HAL_UART_Transmit(&huart1, data, len, timeout) != HAL_OK)
    {
        return 0;
    }
    return 1;
}

int bsp_uart_read_bytes(uint8_t *data, size_t len)
{
    uint32_t primask;

    if(data == NULL)
    {
        return 0;
    }

    primask = __get_PRIMASK();
    __disable_irq();
    if(total_data < len)
    {
        __set_PRIMASK(primask);
        return 0;
    }
    for(size_t i = 0; i < len; i++)
    {
        data[i] = s_buff[tail];
        tail = (tail + 1) % UART_RING_BUFFER_SIZE;
    }
    total_data -= len;
    __set_PRIMASK(primask);
    return 1;
}

uint32_t bsp_uart_available(void)
{
    return total_data;
}

uint32_t bsp_uart_rx_overflow_count(void)
{
    return recover_size;
}

uint32_t bsp_uart_rx_errors(void)
{
    return rx_errors;
}

void bsp_uart_flush(void)
{
    ring_buffer_flush();
}

void HAL_UARTEx_RxEventCallback(UART_HandleTypeDef *huart, uint16_t size)
{
    uint16_t position;
    uint32_t primask;
    (void)size;

    if(huart != &huart1)
    {
        return;
    }

    primask = __get_PRIMASK();
    __disable_irq();
    /* Read the live DMA position: USART and DMA IRQs can arrive out of order. */
    position = UART_RX_BUFFER_SIZE - __HAL_DMA_GET_COUNTER(huart->hdmarx);
    if(position == UART_RX_BUFFER_SIZE)
    {
        position = 0;
    }

    while(rx_position != position)
    {
        ring_buff_push(s_rx_buff[rx_position]);
        rx_position = (rx_position + 1) % UART_RX_BUFFER_SIZE;
    }
    __set_PRIMASK(primask);
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if(huart == &huart1)
    {
        rx_errors |= HAL_UART_GetError(huart);
    }
}