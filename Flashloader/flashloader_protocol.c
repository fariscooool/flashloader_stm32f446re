/**
 * @file flashloader_protocol.c
 * @author Fariscooool (fariscooool@gmail.com)
 * @brief 
 * @version 0.1
 * @date 2026-12-06
 * 
 * @copyright Copyright (c) 2026
 * 
 */


#include "flashloader_protocol.h"
#include <string.h>

#include "fl_flash.h"
#include "fl_port.h"
#include "fl_staging.h"
#include "ymodem.h"


static void out_ch(char c)
{
    fl_port_uart_putc((uint8_t)c);
}

static void out_str(const char *s)
{
    while (*s != '\0') {
        out_ch(*s++);
    }
}

static void out_dec(uint32_t v)
{
    char     buf[11];
    uint32_t i = 0U;

    do {
        buf[i++] = (char)('0' + (char)(v % 10U));
        v /= 10U;
    } while (v != 0U);
    while (i > 0U) {
        out_ch(buf[--i]);
    }
}

static void out_hex(uint32_t v)
{
    for (int shift = 28; shift >= 0; shift -= 4) {
        uint32_t d = (v >> (uint32_t)shift) & 0x0FU;
        out_ch((char)((d < 10U) ? ('0' + (char)d) : ('A' + (char)(d - 10U))));
    }
}

static int in_ch(uint32_t timeout_ms)
{
    return fl_port_uart_getc(timeout_ms);
}

/* 下载进度 */

static uint32_t s_last_pct = 0xFFFFFFFFUL;

static void proto_progress_reset(void)
{
    s_last_pct = 0xFFFFFFFFUL;
}

static void proto_progress(uint32_t done, uint32_t total)
{
    uint32_t pct = (total != 0U) ? ((done * 100U) / total) : 0U;

    if (pct == s_last_pct) {
        return;
    }
    s_last_pct = pct;
    out_str("\r  progress ");
    out_dec(pct);
    out_str("%   ");
}

/* YModem I/O */
static int  ym_get(uint32_t timeout_ms) {return fl_port_uart_getc(timeout_ms);}
static void ym_put(uint8_t c)           {fl_port_uart_putc(c);}
static void ym_flush_in(void)           {fl_port_uart_flush();}

static const ym_io_t s_ym_io = {ym_get, ym_put, ym_flush_in};

/* 菜单实现 */
static void print_banner(void)
{
    out_str("\r\n=====================================\r\n");
    out_str(" FlashLoader  " FLASHLOADER_VERSION "   MCU: " MCU_MODEL "\r\n");
    out_str("=====================================\r\n");
}

static void print_menu(void)
{
    out_str("\r\n[1] YModem download to staging\r\n");
    out_str("[2] Show partition / image info\r\n");
    out_str("[3] Install staging -> APP_A\r\n");
    out_str("[4] Erase staging\r\n");
    out_str("[5] Boot APP_A\r\n");
    out_str("[6] Factory reset (erase info + staging)\r\n");
    out_str("[?] Menu\r\n");
    out_str("> ");
}

static void print_status(fl_status_t st, const char *what)
{
    out_str("\r\n  ");
    out_str(what);
    out_str(": ");
    switch (st) {
    case FL_OK:         out_str("OK");           break;
    case FL_ETIMEOUT:   out_str("TIMEOUT");      break;
    case FL_EABORT:     out_str("ABORTED");      break;
    case FL_ECRC:       out_str("CRC ERROR");    break;
    case FL_EFULL:      out_str("TOO LARGE");    break;
    case FL_EINVAL:     out_str("INVALID ARG");  break;
    case FL_ENOTSUP:    out_str("NOT SUPPORTED");break;
    case FL_ENOIMG:     out_str("NO IMAGE");     break;
    case FL_EBADSTATE:  out_str("BAD STATE");    break;
    case FL_EIO:        out_str("FLASH ERROR");  break;
    default:            out_str("ERROR "); out_dec((uint32_t)(-(int)st)); break;
    }
    out_str("\r\n");
}

static void cmd_download(void)
{
    fl_staging_t    stg;
    ym_cfg_t        cfg;
    ym_file_t       file;
    ym_sink_t       sink;
    fl_status_t     st;

    fl_staging_init(&stg);

    ym_cfg_default(&cfg);
    proto_progress_reset();
    cfg.progress = proto_progress;

    sink = fl_staging_sink(&stg);

    //ADD_DRIVER_HERE
    // (void)fl_boot_begin_download();
    st = ym_receive(&s_ym_io, &sink, &cfg, &file);
    if(st == FL_OK) 
    {
        out_str("\r\n  received ");
        out_dec(file.size);
        out_str(" bytes\r\n");
        //ADD_DRIVER_HERE
        st = fl_boot_register_image(file.size, bl_staging_crc32(&stg));
        print_status(st, "register image");
        if (st == FL_OK) {
            out_str("  image verified, use [3] to install\r\n");
        }
        return;
    }
    print_status(st, "download");
}
