#ifndef __FL_CONFIG_H__
#define __FL_CONFIG_H__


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
#define     FL_USE_EXT_FLASH                1
#endif

/**
 * RAM FLASH配置层，主要是AB分区以及InfoPage的地址配置
 * 
 */
// RAM地址参数
#ifndef     MCU_RAM_START_ADDRESS
#define     MCU_RAM_START_ADDRESS           0x20000000UL
#endif

#ifndef     MCU_RAM_SIZE            
#define     MCU_RAM_SIZE                    0x00020000UL    /* RAM size: 128KB */
#endif

#ifndef     MCU_RAM_END_ADDRESS
#define     MCU_RAM_END_ADDRESS             (MCU_RAM_START_ADDRESS + MCU_RAM_SIZE - 1UL)
#endif

// MCUflash起始地址
#ifndef     MCU_FLASH_START_ADDRESS         
#define     MCU_FLASH_START_ADDRESS         0x08000000UL
#endif

// MCUFlash总大小
#ifndef     MCU_FLASH_SIZE                  
#define     MCU_FLASH_SIZE                  0x00080000UL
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
#define     MCU_FLASHLOADER_SIZE            (MCU_MIN_FLASH_PAGE_SIZE * 3)
#endif

// Flashloader 结束地址
#ifndef     MCU_FLASHLOADER_END_ADDRESS
#define     MCU_FLASHLOADER_END_ADDRESS     (MCU_FLASH_START_ADDRESS + MCU_FLASHLOADER_SIZE - 1U) 
#endif

#ifndef FL_INFO_PAGE_COUNT
#define FL_INFO_PAGE_COUNT      1               /* 扛掉电，非特殊情况下使用两组InfoPage */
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
#define     MCU_INFO_PAGE_END_ADDRESS       (MCU_INFO_PAGE_START_ADDRESS + MCU_MIN_FLASH_PAGE_SIZE * FL_INFO_PAGE_COUNT - 1U)
#endif

// APP起始地址
#ifndef     MCU_APP_START_ADDRESS                 
#define     MCU_APP_START_ADDRESS           (MCU_INFO_PAGE_START_ADDRESS + MCU_INFO_PAGE_SIZE * FL_INFO_PAGE_COUNT)
#endif      

// APP分区大小 
#ifndef     MCU_APP_SIZE                    
#define     MCU_APP_SIZE                    (MCU_FLASH_SIZE - MCU_FLASHLOADER_SIZE - MCU_INFO_PAGE_SIZE * FL_INFO_PAGE_COUNT)
#endif

// APP分区结束地址
#ifndef     MCU_APP_END_ADDRESS             
#define     MCU_APP_END_ADDRESS             (MCU_APP_START_ADDRESS + MCU_APP_SIZE - 1U)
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
#define     MCU_BUFFER_START_ADDRESS        0x00000000
#endif

#ifndef     MCU_BUFFER_SIZE
#define     MCU_BUFFER_SIZE                 0x00008000
#endif

#ifndef     MCU_BUFFER_END_ADDRESS
#define     MCU_BUFFER_END_ADDRESS          (MCU_BUFFER_START_ADDRESS + MCU_BUFFER_SIZE - 1U)
#endif

#ifndef     MCU_BUFFER_REGION
#define     MCU_BUFFER_REGION               FL_REGION_EXT
#endif

#else   

#ifndef     MCU_BUFFER_START_ADDRESS        
#define     MCU_BUFFER_START_ADDRESS        0x00000000
#endif

#ifndef     MCU_BUFFER_SIZE
#define     MCU_BUFFER_SIZE                 0x08000000
#endif

#ifndef     MCU_BUFFER_END_ADDRESS
#define     MCU_BUFFER_END_ADDRESS          (MCU_BUFFER_START_ADDRESS + MCU_BUFFER_SIZE - 1U)
#endif

#ifndef     MCU_BUFFER_REGION
#define     MCU_BUFFER_REGION               FL_REGION_MCU 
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

/* ── APP_B：升级包暂存区。有外部 flash 时放外部，否则在内部紧跟 A ──
 * 注意：外部 flash 上的分区不是可执行地址，不可用于设置 VTOR 或跳转。 */
#define FL_ALIGN_UP(v, a)           (((v) + (a) - 1UL) & ~((a) - 1UL))
#define FL_MIN(a, b)                (((a) < (b)) ? (a) : (b))

/* ═══════════════════════════════════════════════════════════════════════════
 * 运行期参数
 * ═══════════════════════════════════════════════════════════════════════════ */

#ifndef FL_APP_MAX_BOOT_TRIES
#define FL_APP_MAX_BOOT_TRIES       3U              /*!< app 连续未确认启动的最多次数，超限留在 BL */
#endif

#ifndef FL_VERIFY_APP_CRC_ON_BOOT
#define FL_VERIFY_APP_CRC_ON_BOOT   1               /*!< 1: 每次启动校验 A 区 CRC32（耗时与镜像大小成正比） */
#endif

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

#ifndef FL_UPDATE_PROGRESS_STEP
#define FL_UPDATE_PROGRESS_STEP     0x00008000UL    /*!< 搬运时每多少字节持久化一次进度 */
#endif

#endif      //__FL_CONFIG_H__