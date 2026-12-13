#ifndef __BSP_CONFIG_H__
#define __BSP_CONFIG_H__

#include "stm32f4xx_hal_gpio.h"
#include "stm32f446xx.h"

extern SPI_HandleTypeDef hspi2;

#define SPI_CS_PIN      GPIO_PIN_12
#define SPI_CS_PORT     GPIOB


#endif