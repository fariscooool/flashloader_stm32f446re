#ifndef __APP_FLASHLOADER_H__
#define __APP_FLASHLOADER_H__

#include <stddef.h>
#include <stdint.h>

#include "fl_info.h"
#include "fl_type.h"
#include "config.h"

typedef void (*fl_boot_progress_cb_t)(uint32_t done, uint32_t total);

/**
 * 初始化：绑定 flash 驱动、载入 InfoPage。
 * InfoPage 完全无效时尝试从 A 区镜像重建记录（SWD 直接烧过 app 的场景）。
 * 返回 FL_OK（有可用记录）或 FL_ENOIMG（需要串口救砖）,或者其他，。
 */
fl_status_t fl_boot_init(void);

/**
 * @brief  是否需要在启动前执行"暂存区 -> A 区"的搬运 
 * 
 * @return int 
 */
int fl_boot_update_pending(void);

/**
 * @brief 执行（或续做）搬运；成功返回 FL_OK，之后 fl_boot_app_callable() 为真
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_apply_update(void);

/**
 * @brief 检查APP区域镜像是否可以启动：状态、向量表、CRC32全部通过
 * 
 * @return int 
 */
int fl_boot_app_callable(void);

/**
 * @brief 跳转到 A 区（不返回）；调用前会把 boot_tries 加一并持久化
 * 
 */
void fl_boot_jump(void);

/**
 * @brief app 启动成功后调用（清除 boot_tries / 确认镜像），可被 app 复用
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_confirm(void);

/**
 * @brief 手动清零启动失败计数（串口命令强制启动前使用）
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_reset_boot_tries(void);

/**
 * @brief YModem 收完之后登记暂存镜像：复核 CRC32 后写入 READY 状态
 * 
 * @param size 
 * @param crc32 
 * @return fl_status_t 
 */
fl_status_t fl_boot_register_image(uint32_t size, uint32_t crc32);

/**
 * @brief 复核暂存区镜像 CRC32（读 flash 重算）
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_verify_staging(void);

/**
 * @brief 开始一次新的下载：清掉暂存区登记信息，避免"下载到一半掉电"之后
 *        用旧的 CRC 去搬一份被覆盖了一半的镜像，把还能跑的 A 区也写坏。
 *        若之前有未完成的搬运，会退回到"A 区旧镜像"状态。
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_begin_download(void);

/**
 * @brief 擦除整个暂存区
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_erase_staging(void);

/**
 * @brief 恢复出厂：擦 InfoPage + 暂存区，返回 EMPTY 状态
 * 
 * @return fl_status_t 
 */
fl_status_t fl_boot_factory_reset(void);

/**
 * @brief 当前记录（可能为 NULL 语义上的"无记录"，用 fl_info_valid() 判断）
 * 
 * @return const fl_info_record_t* 
 */
const fl_info_record_t *fl_boot_info(void);

/**
 * @brief 状态名（打印用）
 * 
 * @param state 
 * @return const char* 
 */
const char *fl_boot_state_name(uint8_t state);

/**
 * @brief 注册搬运进度回调，可传 NULL 取消
 * 
 * @param cb 
 */
void fl_boot_set_progress_cb(fl_boot_progress_cb_t cb);

#endif