/**
 * @file fl_port.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-12-13
 * 
 * @copyright Copyright (c) 2026
 * 
 */


#include "stm32f4xx_hal.h"
#include "main.h"
#include "bsp_flash.h"
#include "bsp_ext_flash.h"
#include "bsp_uart.h"
#include "fl_port.h"
#include "iwdg.h"
#include "usart.h"
#include "spi.h"
#include "tim.h"

#define UART_PUTC_TIMEOUT   100U

static uint32_t uart_putc_error_cnt = 0;
fl_flash_drv_t fl_drv_t[2];

void fl_port_init(void)
{
    //Init在外部已完成
}

uint32_t fl_port_tick_ms(void)
{
    return HAL_GetTick();
}

void fl_port_wdg_feed(void)
{
    HAL_IWDG_Refresh(&hiwdg);
}

int fl_port_uart_getc(uint32_t timeout_ms)
{
    uint8_t data = 0;
    uint32_t t0 = 0;
    uint8_t ok = 0;
    t0 = HAL_GetTick();
    while (HAL_GetTick() - t0 < timeout_ms)
    {
        if(bsp_uart_read_bytes(&data, 1))
        {
            ok = 1;
            break;
        }
    }
    return ((ok)? (int)data : -1);
}

void fl_port_uart_putc(uint8_t c)
{
    if(!bsp_uart_write_bytes(&c, 1, 100U)){
        uart_putc_error_cnt++;
    }
}

void fl_port_uart_flush(void)
{
    bsp_uart_flush();
}

void fl_port_system_reset(void)
{

}

static void port_deinit_peripherals(void)
{
    /* 先停止正在进行的串口/DMA 传输，再把各外设恢复到反初始化状态 */
    (void)HAL_UART_Abort(&huart1);
    (void)HAL_UART_DeInit(&huart1);     /* USART1 时钟、PA9/PA10、DMA、USART1 IRQ */
    (void)HAL_SPI_DeInit(&hspi2);       /* SPI2 时钟、PB13~PB15、SPI2 IRQ */
    (void)HAL_TIM_Base_DeInit(&htim6);  /* TIM6 时钟 */

    /* PB12 为外部 Flash 片选（GPIO 输出），CubeMX 未生成对应 DeInit，手动恢复默认输入态 */
    HAL_GPIO_DeInit(GPIOB, GPIO_PIN_12);

    /* HAL_RCC_DeInit 不会清外设时钟使能位，这里补齐 */
    __HAL_RCC_DMA2_CLK_DISABLE();
    __HAL_RCC_GPIOA_CLK_DISABLE();
    __HAL_RCC_GPIOB_CLK_DISABLE();
    __HAL_RCC_GPIOH_CLK_DISABLE();
}

void fl_port_jump_to_app(uint32_t app_base)
{
    uint32_t app_stack;
    uint32_t app_reset;

    if ((__get_IPSR() != 0U) || ((__get_CONTROL() & 1U) != 0U) ||
        (__get_PRIMASK() != 0U) ||
        (__get_BASEPRI() != 0U) || (__get_FAULTMASK() != 0U) ||
        (app_base < MCU_APP_START_ADDRESS) ||
        (app_base > BSP_FLASH_END_ADDR - 8U) || ((app_base & 0x1FFU) != 0U))
    {
        Error_Handler();
        return;
    }

    app_stack = *(const uint32_t *)app_base;
    app_reset = *(const uint32_t *)(app_base + 4U);
    if ((app_stack <= MCU_RAM_START_ADDRESS) ||
        (app_stack > MCU_RAM_END_ADDRESS + 1U) || ((app_stack & 7U) != 0U) ||
        ((app_reset & 1U) == 0U) ||
        ((app_reset & ~1UL) < app_base) ||
        ((app_reset & ~1UL) >= BSP_FLASH_END_ADDR))
    {
        Error_Handler();
        return;
    }

    port_deinit_peripherals();

    if (HAL_RCC_DeInit() != HAL_OK)
    {
        Error_Handler();
        return;
    }

    __disable_irq();
    if (HAL_DeInit() != HAL_OK)
    {
        Error_Handler();
        return;
    }

    /* 外设已全部反初始化，清掉剩余的时钟使能位，恢复为复位默认值 */
    RCC->AHB1ENR = 0U;
    RCC->AHB2ENR = 0U;
    RCC->AHB3ENR = 0U;
    RCC->APB1ENR = 0U;
    RCC->APB2ENR = 0U;

    SysTick->CTRL = 0U;
    SysTick->LOAD = 0U;
    SysTick->VAL = 0U;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;
    for (uint32_t i = 0; i < (sizeof(NVIC->ICER) / sizeof(NVIC->ICER[0])); i++)
    {
        NVIC->ICER[i] = 0xFFFFFFFFUL;
        NVIC->ICPR[i] = 0xFFFFFFFFUL;
    }
    for (uint32_t i = 0; i < (sizeof(NVIC->IP) / sizeof(NVIC->IP[0])); i++)
    {
        NVIC->IP[i] = 0U;
    }
    SCB->AIRCR = (0x05FAUL << SCB_AIRCR_VECTKEY_Pos);
    SCB->VTOR = app_base;
    __DSB();
    __ISB();

    /* IWDG 一旦启动无法关闭，跳转前刷新一次给 APP 留出完整超时窗口；APP 必须自行持续喂狗 */
    fl_port_wdg_feed();

    /* No C stack access is permitted after switching to the application's MSP. */
    __asm volatile (
        "msr msp, %0\n"
        "movs r2, #0\n"
        "msr control, r2\n"
        "isb\n"
        "cpsie i\n"
        "bx %1\n"
        :
        : "r" (app_stack), "r" (app_reset)
        : "r2", "memory"
    );
    __builtin_unreachable();
}

static fl_status_t ext_flash_erase_range(uint32_t addr, uint32_t len)
{
    if(bsp_ef_erase_range(addr, len))
    {
        return FL_OK;
    }
    return FL_ENOTSUP;
}

static fl_status_t ext_flash_write(uint32_t addr, const void *buf, uint32_t len)
{

    if(bsp_ef_write(addr, buf, len))
    {
        return FL_OK;
    }

    return FL_ENOTSUP;
}

static fl_status_t ext_flash_read(uint32_t addr, void *buf, uint32_t len)
{
    if(bsp_ef_read(addr, buf, len))
    {
        return FL_OK;
    }
    return FL_ENOTSUP;
}

static uint32_t ext_flash_erase_size(uint32_t addr)
{
    return 0x1000;
}

const fl_flash_drv_t *fl_port_flash_drv(fl_region_t region)
{

    if((region != FL_REGION_EXT) && (region != FL_REGION_MCU))
    {
        return NULL;
    }

    if(region == FL_REGION_EXT)
    {
        fl_drv_t[FL_REGION_EXT].erase = ext_flash_erase_range;
        fl_drv_t[FL_REGION_EXT].write = ext_flash_write;
        fl_drv_t[FL_REGION_EXT].read  = ext_flash_read;
        fl_drv_t[FL_REGION_EXT].erase_size = ext_flash_erase_size;
        fl_drv_t[FL_REGION_EXT].init  = NULL;
        fl_drv_t[FL_REGION_EXT].size  = MCU_BUFFER_SIZE;
        fl_drv_t[FL_REGION_EXT].start = MCU_BUFFER_START_ADDRESS;
    }
    if(region == FL_REGION_MCU)
    {
        fl_drv_t[FL_REGION_MCU].erase = bsp_flash_erase;
        fl_drv_t[FL_REGION_MCU].write = bsp_flash_write;
        fl_drv_t[FL_REGION_MCU].read  = bsp_flash_read;
        fl_drv_t[FL_REGION_MCU].init  = bsp_flash_init;
        fl_drv_t[FL_REGION_MCU].erase_size = bsp_flash_erase_size;
        fl_drv_t[FL_REGION_MCU].start = MCU_INFO_PAGE_START_ADDRESS;
        fl_drv_t[FL_REGION_MCU].size  = MCU_INFO_PAGE_SIZE * FL_INFO_PAGE_COUNT + MCU_APP_SIZE;
    }

    return &fl_drv_t[region];
}

