#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "stm32f4xx_hal.h"
#include "bsp_uart.h"

DMA_HandleTypeDef hdma_usart1_rx;
UART_HandleTypeDef huart1 = { HAL_UART_STATE_READY, 0, &hdma_usart1_rx };
static uint8_t *dma_buffer;
static uint16_t dma_size;
static uint16_t dma_position;
static uint32_t primask;
static HAL_StatusTypeDef start_result = HAL_OK;

uint32_t __get_PRIMASK(void) { return primask; }
void __disable_irq(void) { primask = 1; }
void __set_PRIMASK(uint32_t value) { primask = value; }

HAL_StatusTypeDef HAL_UARTEx_ReceiveToIdle_DMA(UART_HandleTypeDef *huart, uint8_t *data, uint16_t size)
{
    if(start_result != HAL_OK) return start_result;
    dma_buffer = data;
    dma_size = size;
    dma_position = 0;
    huart->hdmarx->counter = size;
    huart->RxState = HAL_UART_STATE_BUSY_RX;
    return HAL_OK;
}

HAL_StatusTypeDef HAL_UART_Transmit(UART_HandleTypeDef *huart, const uint8_t *data, uint16_t size, uint32_t timeout)
{
    (void)huart;
    (void)data;
    (void)size;
    (void)timeout;
    return HAL_OK;
}

uint32_t HAL_UART_GetError(UART_HandleTypeDef *huart) { return huart->ErrorCode; }

static void receive(unsigned int count, unsigned int first)
{
    for(unsigned int i = 0; i < count; i++)
    {
        dma_buffer[dma_position++] = (uint8_t)(first + i);
        if(dma_position == dma_size) dma_position = 0;
        hdma_usart1_rx.counter = dma_size - dma_position;
        if(dma_position == dma_size / 2 || dma_position == 0)
            HAL_UARTEx_RxEventCallback(&huart1, dma_position);
    }
}

int main(void)
{
    uint8_t out[4096];
    UART_HandleTypeDef other = { HAL_UART_STATE_READY, 0, &hdma_usart1_rx };

    start_result = HAL_ERROR;
    assert(!bsp_uart_init());
    start_result = HAL_OK;
    assert(bsp_uart_init());
    assert(!bsp_uart_init());

    receive(3, 10);
    HAL_UARTEx_RxEventCallback(&other, 3);
    assert(bsp_uart_available() == 0);
    HAL_UARTEx_RxEventCallback(&huart1, 3);
    HAL_UARTEx_RxEventCallback(&huart1, 1);
    assert(bsp_uart_available() == 3);
    assert(!bsp_uart_read_bytes(out, 4));
    assert(!bsp_uart_read_bytes(NULL, 1));
    primask = 1;
    assert(bsp_uart_read_bytes(out, 3));
    assert(primask == 1);
    primask = 0;
    assert(out[0] == 10 && out[1] == 11 && out[2] == 12);

    receive(5000, 0);
    HAL_UARTEx_RxEventCallback(&huart1, 0);
    assert(bsp_uart_available() == sizeof(out));
    assert(bsp_uart_rx_overflow_count() == 5000 - sizeof(out));
    assert(bsp_uart_read_bytes(out, sizeof(out)));
    for(unsigned int i = 0; i < sizeof(out); i++)
        assert(out[i] == (uint8_t)(i + 5000 - sizeof(out)));

    huart1.ErrorCode = 8;
    HAL_UART_ErrorCallback(&huart1);
    assert(bsp_uart_rx_errors() == 8);
    huart1.RxState = HAL_UART_STATE_READY;
    assert(bsp_uart_init());
    assert(bsp_uart_rx_errors() == 0);
    assert(bsp_uart_rx_overflow_count() == 0);
    puts("bsp_uart tests passed");
    return 0;
}
