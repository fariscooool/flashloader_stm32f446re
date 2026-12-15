#ifndef __FL_INFO_H__
#define __FL_INFO_H__

#include <stdint.h>
#include <stddef.h>

#include "fl_type.h"


/*
 * InfoPage 记录：双页轮转（page 0 / page 1 …），每页存一条完整记录。
 * 写新记录时先擦"较旧"的那一页再写，因此任何时刻断电都至少有一页完整。
 * 记录本身带 CRC32，且固定为 64 字节（见 fl_info.c 的静态断言）。
 */

#define FL_INFO_MAGIC           0x464C4946UL    /* "FLIF" */
#define FL_INFO_VERSION         0x0001


typedef enum {  
    FL_IMG_EMPTY    = 0,    /* 暂存区无镜像 */
    FL_IMG_DOWNLOADING,     /* 暂存区正在接收数据 */
    FL_IMG_READY,           /* 暂存区数据完整且CRC验证通过，准备搬运数据 */
    FL_IMG_LOADING,         /* 正在从缓存区将数据迁移至APP区 */
    FL_IMG_VALID,           /* APP区镜像有效，可以启动 */
    FL_IMG_INVALID          /* APP区镜像损坏 */
}fl_img_state_t;

typedef struct {
    uint32_t    magic;          /**MAGIC值，用于标记InfoPage区是否被写入或者是否损毁 */
    uint16_t    version;        /**FlashLoader软件版本 */
    uint16_t    seq;            /*!< 递增序号，用于在两页之间选最新记录 */
    uint8_t     state;          /*!< fl_img_state_t */
    uint8_t     flags;          /**无效位 */
    uint16_t    reserved0;
    uint32_t    app_base;       /*!< A 区基地址（防止分区表变更后误用旧记录） */
    uint32_t    app_size;       /*!< A 区镜像长度 */
    uint32_t    app_crc32;
    uint32_t    stg_base;       /*!< 暂存区基地址 */
    uint32_t    stg_size;       /*!< 暂存区镜像长度 */
    uint32_t    stg_crc32;
    uint32_t    load_progress;  /*!< 已搬运到 A 区的字节数（掉电续搬） */
    uint32_t    boot_tries;     /*!< app 连续未确认启动次数 */
    uint32_t    img_flags;      /*!< 镜像自身标志（保留） */
    uint32_t    reserved1[3];
    uint32_t    crc;            /*!< 本记录 CRC32，覆盖 crc 之前的全部字节 */
} fl_info_record_t;

/**
 * @brief 获取默认InfoPage参数
 * 
 * @param rec 指针指向infopage信息结构体
 */
void fl_info_default(fl_info_record_t *rec);

/**
 * @brief 加载已存储的InfoPage参数到s_ctx
 * 
 * @return fl_status_t 
 */
fl_status_t fl_info_load(void);

/**
 * @brief 获取最新的InfoPage参数
 * 
 * @return const fl_info_record_t* 
 */
const fl_info_record_t *fl_info_get(void);

/**
 * @brief InfoPage是否确认存在
 * 
 * @return int 
 */
int fl_info_valid(void);

/**
 * @brief 将最新的Info Page参数存储到Flash中
 * 
 * @param rec 
 * @return fl_status_t 
 */
fl_status_t fl_info_commit(const fl_info_record_t *rec);

/**
 * @brief 快捷更新InfoPage参数
 * 
 * @param mutator 
 * @return fl_status_t 
 */
fl_status_t fl_info_update(void (*mutator)(fl_info_record_t *rec));

/**
 * @brief 擦除所有Info Page参数
 * 
 * @return fl_status_t 
 */
fl_status_t fl_info_erase_all(void);

/**
 * @brief 获取InfoPage参数大小
 * 
 * @return uint32_t 
 */
uint32_t fl_info_record_size(void);

#endif