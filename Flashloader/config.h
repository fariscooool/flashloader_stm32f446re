#ifndef __FL_CONFIG_H__
#define __FL_CONFIG_H__

//部分驱动未加，用ADD_DRIVER_HERE标记，防止忘记
//ADD_DRIVER_HERE
//ADD_DRIVER_HERE
//ADD_DRIVER_HERE

#ifndef     MCU_MODEL
#define     MCU_MODEL                        "STM32F446RET6"
#endif

#ifndef     FLASHLOADER_VERSION
#define     FLASHLOADER_VERSION             "V1.0.00"
#endif

/**
 * 平台开关
 */

#ifndef     FL_USE_EXT_FLASH
#define     FL_USE_EXT_FLASH                0
#endif

/**
 * FLASH配置层，主要是AB分区以及InfoPage的地址配置
 * 
 */
// MCUflash起始地址
#ifndef     MCU_FLASH_START_ADDRESS         
#define     MCU_FLASH_START_ADDRESS         0x08000000UL
#endif

// MCUFlash总大小
#ifndef     MCU_FLASH_SIZE                  
#define     MCU_FLASH_SIZE                  0x00800000UL
#endif

// MCU Flash结尾地址
#ifndef     MCU_FLASH_END_ADDRESS           
#define     MCU_FLASH_END_ADDRESS           (MCU_FLASH_START_ADDRESS + MCU_FLASH_SIZE - 1UL)
#endif

// Flash最小擦除单位
#ifndef     MCU_MIN_FLASH_PAGE_SIZE         
#define     MCU_MIN_FLASH_PAGE_SIZE         0x00004000UL    /*!< 最小擦除单位：STM32F446 最小扇区 16KB */
#endif

// Flashloader 起始地址
#ifndef     MCU_FLASHLOADER_START_ADDRESS         
#define     MCU_FLASHLOADER_START_ADDRESS   MCU_FLASH_START_ADDRESS
#endif      

// Flashloader 大小
#ifndef     MCU_FLASHLOADER_SIZE            
#define     MCU_FLASHLOADER_SIZE            (MCU_MIN_FLASH_PAGE_SIZE * 2)
#endif

// Flashloader 结束地址
#ifndef     MCU_FLASHLOADER_END_ADDRESS
#define     MCU_FLASHLOADER_END_ADDRESS     (MCU_FLASH_START_ADDRESS + MCU_FLASHLOADER_SIZE - 1U) 
#endif

// Flashloader InfoPage 起始地址
#ifndef     MCU_INFO_PAGE_START_ADDRESS           
#define     MCU_INFO_PAGE_START_ADDRESS     (MCU_FLASHLOADER_START_ADDRESS + MCU_FLASHLOADER_SIZE)        // InfoPage 地址
#endif

// InfoPage 总大小，基本都为一个最小扇区的大小
#ifndef     MCU_INFO_PAGE_SIZE              
#define     MCU_INFO_PAGE_SIZE              MCU_MIN_FLASH_PAGE_SIZE
#endif

#ifndef     MCU_INFO_PAGE_END_ADDRESS              
#define     MCU_INFO_PAGE_END_ADDRESS       (MCU_INFO_PAGE_START_ADDRESS + MCU_MIN_FLASH_PAGE_SIZE - 1U)
#endif

#ifndef FL_INFO_PAGE_COUNT
#define FL_INFO_PAGE_COUNT      2               /* 扛掉电，使用两组InfoPage */
#endif

// APP起始地址
#ifndef     MCU_APP_START_ADDRESS                 
#define     MCU_APP_START_ADDRESS           (MCU_INFO_PAGE_START_ADDRESS + MCU_MIN_FLASH_PAGE_SIZE * FL_INFO_PAGE_COUNT)
#endif      

// APP分区大小 
#ifndef     MCU_APP_SIZE                    
#define     MCU_APP_SIZE                    (MCU_FLASH_SIZE - MCU_FLASHLOADER_SIZE - MCU_INFO_PAGE_SIZE)
#endif

// APP分区结束地址
#ifndef     MCU_APP_END_ADDRESS             
#define     MCU_APP_END_ADDRESS             (MCU_FLASH_START_ADDRESS + MCU_FLASH_SIZE - 1U)
#endif  

/**
 * 缓冲区(BUFFER)信息
 * 根据是否使用外部存储区分BUFFER地址，需要手动填入。
 */
typedef enum {
    FL_REGION_MCU = 0,
    FL_REGION_EXT = 1
} fl_region_t;


#if         FL_USE_EXT_FLASH

#ifndef     MCU_BUFFER_START_ADDRESS
#define     MCU_BUFFER_START_ADDRESS
#endif

#ifndef     MCU_BUFFER_SIZE
#define     MCU_BUFFER_SIZE
#endif

#ifndef     MCU_BUFFER_END_ADDRESS
#define     MCU_BUFFER_END_ADDRESS
#endif

#ifndef     MCU_BUFFER_REGION
#define     MCU_BUFFER_REGION       FL_REGION_EXT
#endif

#else   

#ifndef     MCU_BUFFER_START_ADDRESS        
#define     MCU_BUFFER_START_ADDRESS    0x00000000
#endif

#ifndef     MCU_BUFFER_SIZE
#define     MCU_BUFFER_SIZE
#endif

#ifndef     MCU_BUFFER_END_ADDRESS
#define     MCU_BUFFER_END_ADDRESS
#endif

#ifndef     MCU_BUFFER_REGION
#define     MCU_BUFFER_REGION       FL_REGION_MCU 
#endif

#endif


/* 编译期布局自检（配置错误在编译期暴露，而不是上电后） */
#if defined(__cplusplus) || (defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L)
#define FL_STATIC_ASSERT(cond, msg) _Static_assert(cond, msg)
#else
#define FL_SA_CAT_(a, b)            a##b
#define FL_SA_CAT(a, b)             FL_SA_CAT_(a, b)
#define FL_STATIC_ASSERT(cond, msg) typedef char FL_SA_CAT(fl_sa_, __LINE__)[(cond) ? 1 : -1]
#endif

/* ═══════════════════════════════════════════════════════════════════════════
 * 运行期参数
 * ═══════════════════════════════════════════════════════════════════════════ */

/* YModem 参数 */
#ifndef YM_MAX_SIZE
#define YM_MAX_SIZE             MCU_APP_SIZE    /*!< 单次可下载的最大镜像尺寸 */
#endif

#ifndef YM_MAX_RETRY            
#define YM_MAX_RETRY            10U             /*!< 单包最大重试次数 */
#endif

#ifndef YM_CHAR_TIMEOUT_MS
#define YM_CHAR_TIMEOUT_MS      1000U           /*!< 单字节接收超时 */
#endif

#ifndef YM_EOT_NAK_FIRST
#define YM_EOT_NAK_FIRST        1               /*!< 1: 首次 EOT 回 NAK（兼容 lrzsz 习惯） */
#endif

#endif      //__FL_CONFIG_H__