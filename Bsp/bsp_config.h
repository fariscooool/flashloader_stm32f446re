#ifndef __BSP_CONFIG_H__
#define __BSP_CONFIG_H__

#include "stm32f4xx_hal.h"

extern SPI_HandleTypeDef hspi2;

extern UART_HandleTypeDef huart1;
extern DMA_HandleTypeDef hdma_usart1_rx;

#define SPI_CS_PIN      GPIO_PIN_12
#define SPI_CS_PORT     GPIOB


#endif