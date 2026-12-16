/**
 * @file ymodem.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief YModem协议，协议内容将在Docs中的YModem.md中总结
 * @version 0.1
 * @date 2026-12-02
 * 
 * @copyright Copyright (c) 2026
 * 
 */

#include "ymodem.h"
#include "fl_crc.h"
#include "config.h"
#include "fl_port.h"

#include <string.h>

#define YM_SOH      0x01        // 128字节包
#define YM_STX      0x02        // 1024字节包
#define YM_EOT      0x04        // 传输结束
#define YM_ACK      0x06        // 正确接收ACK
#define YM_NAK      0x15        // 错误接收ACK
#define YM_CAN      0x18        // 中止传输
#define YM_CRC_REQ  0x43        // 请求数据 "C"
#define YM_PKT_128  128U
#define YM_PKT_1K   1024U

#define YM_T_EOT    0U
#define YM_T_128    1U
#define YM_T_1K     2U

#define YM_RES_OK       1
#define YM_RES_TIMEOUT  0
#define YM_RES_ABORT    (-1)

typedef struct {
    uint8_t type;
    uint8_t seq;
    uint16_t len;
    uint8_t data[YM_PKT_1K];
} ym_packet_t;


static int ym_get_byte(const ym_io_t *io, uint32_t timeout_ms, uint8_t *out)
{
    if(io == NULL){
        return YM_RES_ABORT;
    }

    int c = io->getc(timeout_ms);

    if (c < 0)
    {
        return (c == -1)? YM_RES_TIMEOUT : YM_RES_ABORT;
    }

    *out = (uint8_t)c;
    return YM_RES_OK;
}

static void ym_flush(const ym_io_t *io)
{
    if(io->flush != NULL)
    {
        io->flush();
    }
}

void ym_abort(const ym_io_t *io)
{
    if(io == NULL)
    {
        return;
    }

    io->putc(YM_CAN);
    io->putc(YM_CAN);
    ym_flush(io);
}

/*-------解析YM包-------------------------------------------------- */

static fl_status_t ym_read_packet(const ym_io_t *io, uint32_t timeout_ms, ym_packet_t *pkt)
{
    uint8_t  b;
    uint8_t  seq;
    uint8_t  seq_inv;
    uint8_t  crc_hi;
    uint8_t  crc_lo;
    uint32_t noise = 0U;
    uint16_t i;

    for(;;)
    {
        int r = ym_get_byte(io, timeout_ms, &b);
        if(r == YM_RES_TIMEOUT) {
            return FL_ETIMEOUT;
        }
        if(r == YM_RES_ABORT) {
            return FL_EABORT;
        }
        if(b == YM_SOH) {
            pkt->type = YM_T_128;
            pkt->len = YM_PKT_128;
            break;
        }
        if(b == YM_STX) {
            pkt->type = YM_T_1K;
            pkt->len = YM_PKT_1K;
            break;
        }
        if(b == YM_EOT) {
            pkt->type = YM_T_EOT;
            pkt->len = 0U;
            pkt->seq = 0U;
            return FL_OK;
        }
        if(b == YM_CAN) {
            if((ym_get_byte(io, 100U, &b) == YM_RES_OK) && b == YM_CAN) {
                return FL_EABORT;
            }
            continue;
        }
        if(++noise > 64U) {
            return FL_EINVAL;
        }
    }

    // 获取seq和反码
    if((ym_get_byte(io, timeout_ms, &seq) != YM_RES_OK) || 
       (ym_get_byte(io, timeout_ms, &seq_inv) != YM_RES_OK)) {
        return FL_ETIMEOUT;
    }
    if((uint8_t)(seq ^ seq_inv) != 0xFFU) {
        return FL_EINVAL;
    }
    // 获取数据
    for(i = 0; i < pkt->len; i++) {
        if(ym_get_byte(io, timeout_ms, &pkt->data[i]) != YM_RES_OK) {
            return FL_ETIMEOUT;
        }
    }
    // 获取CRC校验码 
    if((ym_get_byte(io, timeout_ms, &crc_hi) != YM_RES_OK) || 
       (ym_get_byte(io, timeout_ms, &crc_lo) != YM_RES_OK)) {
        return FL_ETIMEOUT;
    }
    if(fl_crc16(pkt->data, pkt->len) != (uint16_t)(((uint16_t)crc_hi << 8) | crc_lo)) {
        return FL_ECRC;
    }
    pkt->seq = seq;
    return FL_OK;

}

static fl_status_t ym_wait_header(const ym_io_t *io, const ym_cfg_t *cfg, ym_packet_t *pkt)
{
    uint32_t tries;

    for(tries = 0; tries < cfg->retry_max; tries++)
    {
        fl_status_t st;
        
        io->putc(YM_CRC_REQ);
        st = ym_read_packet(io, cfg->char_timeout_ms, pkt);
        if(st == FL_ETIMEOUT)
        {
            continue;
        }
        if(st == FL_EABORT)
        {
            return FL_EABORT;
        }
        if((st != FL_OK) || (pkt->seq != 0x00) || (pkt->type == YM_T_EOT))
        {
            io->putc(YM_NAK);
            ym_flush(io);
            continue;
        }
        return FL_OK;
    }

    return FL_ETIMEOUT;
}

static void ym_prase_header(const uint8_t *data, uint16_t len, ym_file_t *file)
{
    uint16_t     i = 0U;
    uint16_t     n = 0U;
    uint32_t     v = 0U;
    int          has_digits = 0;

    memset(file, 0, sizeof(*file));

    /* 获取文件名 */
    for(n = 0; n < (YM_NAME_MAX - 1); n++)
    {
        if(data[n] == 0x00) break;
        file->name[n] = (char)data[n];
    }
    file->name[++n] = '\0';

    i = n;
    /* 处理帧长度信息 */
    while ((i < len) && (data[i] == 0))
    {
        i++;
    }
    while ((i < len) && (data[i] >= (uint8_t)'0') && (data[i] <= (uint8_t)'9'))
    {
        v = (v * 10U) + (uint32_t)(data[i] - (uint8_t)'0');
        has_digits = 1;
        i++;
    }
    file->declared_size = (has_digits)? v : 0U;
}

static void ym_close_batch(const ym_io_t *io, const ym_cfg_t *cfg, ym_packet_t *pkt)
{
    uint32_t tries;

    for(tries = 0; tries < cfg->retry_max; tries++)
    {
        fl_status_t st;

        io->putc(YM_CRC_REQ);
        st = ym_read_packet(io, cfg->char_timeout_ms, pkt);
        if(st == FL_ETIMEOUT)
        {
            continue;
        }
        if(st != FL_OK)
        {
            return;
        }
        if(pkt->type == YM_T_EOT)
        {
            io->putc(YM_ACK);
            return;
        }
        if((pkt->type != YM_T_EOT) && (pkt->seq == 0))
        {
            if(pkt->data[0] == 0U)
            {
                io->putc(YM_ACK);
            }
            else
            {
                ym_abort(io);
            }
            return;
        }
    }
}

void ym_cfg_default(ym_cfg_t *cfg)
{
    if(cfg == NULL)
    {
        return;
    }

    cfg->max_size           = YM_MAX_SIZE;
    cfg->retry_max          = YM_MAX_RETRY;
    cfg->char_timeout_ms    = YM_CHAR_TIMEOUT_MS;
    cfg->eot_nak_first      = YM_EOT_NAK_FIRST;
    cfg->progress           = NULL;
}

fl_status_t ym_receive(const ym_io_t *io, const ym_sink_t *sink,    
                       const ym_cfg_t *cfg, ym_file_t *file)
{
    ym_packet_t pkt;
    fl_status_t st;
    uint8_t     expect    = 1U;
    uint32_t    retry     = 0U;
    int         eot_seen  = 0;

    if((io == NULL) || (sink == NULL) || (cfg == NULL) || (file == NULL) || (io->putc == NULL) || (io->getc == NULL))
    {
        return FL_EINVAL;
    } 
    
    // ymodem 协议
    /* 1 握手上传头 */
    st = ym_wait_header(io, cfg, &pkt);
    if(st != FL_OK)
    {
        return st;
    }
    /* 处理帧头 包含文件名等信息 */
    ym_prase_header(pkt.data, pkt.len, file);
    if(file->name[0] == '\0'){
        io->putc(YM_ACK);
        return FL_OK;
    }
    io->putc(YM_ACK);
    io->putc(YM_CRC_REQ);

    /* 2 文件内容传输和确认 */
    if(file->declared_size > cfg->max_size)
    {
        ym_abort(io);
        return FL_EFULL;
    }
    if(sink->begin != NULL)
    {
        st = sink->begin(sink->ctx, file->declared_size);
        if(st != FL_OK)
        {
            ym_abort(io);
            return st;
        }
    }

    for(;;)
    {
        st = ym_read_packet(io, cfg->char_timeout_ms, &pkt);
        if(st == FL_EABORT)
        {
            return FL_EABORT;
        }
        if(st != FL_OK)
        {
            if(++retry > cfg->retry_max) {
                ym_abort(io);
                return st;
            }
            io->putc(YM_NAK);
            ym_flush(io);
            continue;
        }

        if(pkt.type == YM_T_EOT)
        {
            if((cfg->eot_nak_first != 0) && (eot_seen == 0))
            {
                eot_seen = 1;
                io->putc(YM_NAK);
                continue;
            }
            io->putc(YM_ACK);
            // 结束后发现传输的数据长度与实际接收到的数据大小不一致
            if((file->declared_size != 0) && (file->size != file->declared_size))
            {
                ym_abort(io);
                return FL_EIO;
            }
            ym_close_batch(io, cfg, &pkt);
            return FL_OK;
        }
        /* 是需要的数据包，获取并存入对应Flash中 */
        if(pkt.seq == expect)
        {
            uint32_t len = pkt.len;

            if(file->declared_size != 0){
                uint32_t remain = file->declared_size - file->size;
                if(len > remain)
                {
                    len = remain;
                }
            }
            if(file->size + len > cfg->max_size)
            {
                ym_abort(io);
                return FL_EFULL;
            }

            if((len != 0) && (sink->write != NULL))
            {
                st = sink->write(sink->ctx, file->size, pkt.data, len);
                if(st != FL_OK)
                {
                    ym_abort(io);
                    return st;
                }
            }
            file->size += len;
            expect      = (uint8_t)(expect + 1U);
            retry       = 0U;
            eot_seen    = 0U;
            io->putc(YM_ACK);
            if(cfg->progress != NULL)
            {
                cfg->progress(file->size, file->declared_size);
            }
            /* 喂狗 */
            fl_port_wdg_feed();
        }
        else if(pkt.seq == (expect - 1))
        {
            io->putc(YM_ACK);
            ym_flush(io);
        }
        else
        {
            if(++retry > cfg->retry_max)
            {
                ym_abort(io);
                return FL_EINVAL;
            }
            io->putc(YM_NAK);
            ym_flush(io);
        }
    }
}


