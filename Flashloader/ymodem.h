#ifndef __YMODEM_H__
#define __YMODEM_H__

#include <stdint.h>
#include <stddef.h>

#include "fl_type.h"

#define YM_NAME_MAX     64U

/**
 * 传输层 I/O：与 UART 解耦，方便单元测试注入字节流。
 * getc 约定：返回 0~255 为收到的字节；-1 为超时；小于 -1 为底层致命错误。
 */
typedef struct {
    int  (*getc)(uint32_t timeout_ms);
    void (*putc)(uint8_t c);
    void (*flush)(void);        /*!< 可为 NULL：丢弃接收缓冲 */
} ym_io_t;

/** 数据落地接口：可以在接收过程中流式写入 flash */
typedef struct {
    fl_status_t (*begin)(void *ctx, uint32_t size_hint);
    fl_status_t (*write)(void *ctx, uint32_t offset, const uint8_t *data, uint32_t len);
    void        *ctx;
} ym_sink_t;

typedef struct {
    char     name[YM_NAME_MAX];     /*!< 文件名 */
    uint32_t declared_size;         /*!< 包头声明的长度，0 表示未声明 */
    uint32_t size;                  /*!< 实际接收长度 */
} ym_file_t;

typedef struct {
    uint32_t max_size;              /*!< 允许的最大文件长度 */
    uint32_t retry_max;             /*!< 单包最大重试次数 */
    uint32_t char_timeout_ms;       /*!< 单字节接收超时 */
    int      eot_nak_first;         /*!< 1: 首个 EOT 回 NAK（lrzsz 兼容） */
    void   (*progress)(uint32_t received, uint32_t total);
} ym_cfg_t;

/**
 * @brief 发送CAN CAN，告诉上位机终止传输。
 * 
 * @param io 外部接口，解耦。
 */
void ym_abort(const ym_io_t *io);

/**
 * @brief 获取ymconfig默认参数
 * 
 * @param cfg 
 */
void ym_cfg_default(ym_cfg_t *cfg);

/**
 * @brief ymodem 协议处理函数
 * 
 * @param io    数据发送/接收接口
 * @param sink  暂存区接口，用于存储已接收的数据
 * @param cfg   控制参数，主要包含文件长度、超时时间等
 * @param file  升级包信息
 * @return fl_status_t 
 */
fl_status_t ym_receive(const ym_io_t *io, const ym_sink_t *sink,    
                       const ym_cfg_t *cfg, ym_file_t *file);

#endif