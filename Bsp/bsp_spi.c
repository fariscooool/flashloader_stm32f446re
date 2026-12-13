/**
 * @file bsp_spi.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-11-22
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include "bsp_spi.h"
#include "stddef.h"


#define SPI_RX_BUFFER_SIZE      64
#define SPI_TX_BUFFER_SIZE      64
#define SPI_TIMEOUT 0xFFF
#define SPI_XFER_MAX_SIZE       0xFFFFU

// SPI 接口以及片选信号
static struct {
    SPI_HandleTypeDef *spi;
    GPIO_TypeDef *cs_port;
    uint16_t cs_pin;
} spi_inf;

typedef enum {
    CS_LOW,
    CS_HIGH,
} cs_type_t;

static void bsp_cs_set(cs_type_t cs)
{
    if (spi_inf.cs_port == NULL)
    {
        return;
    }

    if (cs == CS_HIGH)
    {
        HAL_GPIO_WritePin(spi_inf.cs_port, spi_inf.cs_pin, GPIO_PIN_SET);
    }
    else
    {
        HAL_GPIO_WritePin(spi_inf.cs_port, spi_inf.cs_pin, GPIO_PIN_RESET);
    }
    
}

void bsp_spi_init(SPI_HandleTypeDef *spi, GPIO_TypeDef *cs_port, uint16_t cs_pin)
{
    // 初始化配置已经在外面做好了
    if (spi == NULL)
    {
        return;
    }

    spi_inf.spi = spi;
    spi_inf.cs_port = cs_port;
    spi_inf.cs_pin = cs_pin;

    // 片选默认拉高(低有效),避免上电后一直选中从机
    bsp_cs_set(CS_HIGH);
}

void bsp_spi_cs_select(void)
{
    if (spi_inf.spi == NULL)
    {
        return;
    }

    bsp_cs_set(CS_LOW);
}

void bsp_spi_cs_deselect(void)
{
    if (spi_inf.spi == NULL)
    {
        return;
    }

    bsp_cs_set(CS_HIGH);
}

static bool spi_write_raw(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U || len > SPI_XFER_MAX_SIZE || spi_inf.spi == NULL)
    {
        return false;
    }

    if (HAL_SPI_Transmit(spi_inf.spi, (uint8_t *)data, (uint16_t)len, (uint32_t)SPI_TIMEOUT) != HAL_OK)
    {
        HAL_SPI_Abort(spi_inf.spi);
        return false;
    }

    return true;
}

static bool spi_read_raw(uint8_t *data, size_t len)
{
    if (data == NULL || len == 0U || len > SPI_XFER_MAX_SIZE || spi_inf.spi == NULL)
    {
        return false;
    }

    if (HAL_SPI_Receive(spi_inf.spi, data, (uint16_t)len, (uint32_t)SPI_TIMEOUT) != HAL_OK)
    {
        HAL_SPI_Abort(spi_inf.spi);
        return false;
    }

    return true;
}

static bool spi_transfer_raw(const uint8_t *tdata, uint8_t *rdata, size_t len)
{
    if (tdata == NULL || rdata == NULL || len == 0U || len > SPI_XFER_MAX_SIZE || spi_inf.spi == NULL)
    {
        return false;
    }

    if (HAL_SPI_TransmitReceive(spi_inf.spi, (uint8_t *)tdata, rdata, (uint16_t)len, (uint32_t)SPI_TIMEOUT) != HAL_OK)
    {
        HAL_SPI_Abort(spi_inf.spi);
        return false;
    }

    return true;
}

bool bsp_spi_write(const uint8_t *data, size_t len)
{
    return spi_write_raw(data, len);
}

bool bsp_spi_read(uint8_t *data, size_t len)
{
    return spi_read_raw(data, len);
}

bool bsp_spi_transfer(const uint8_t *tdata, uint8_t *rdata, size_t len)
{
    return spi_transfer_raw(tdata, rdata, len);
}