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
#include "app_flashloader.h"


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
        st = fl_boot_register_image(file.size, fl_staging_crc32(&stg));
        print_status(st, "register image");
        if (st == FL_OK) {
            out_str("  image verified, use [3] to install\r\n");
        }
        return;
    }
    print_status(st, "download");
}

static void cmd_download(void)
{
    fl_staging_t    stg;
    ym_cfg_t        cfg;
    ym_file_t       file;
    ym_sink_t       sink;
    fl_status_t     st;

    fl_staging_init(&st);

    ym_cfg_default(&cfg);
    proto_progress_reset();
    cfg.progress = proto_progress;

    sink = fl_staging_sink(&stg);

    out_str("\r\n  Waiting for YModem (SOH/STX, CRC mode)...\r\n");
    (void)fl_boot_begin_download();
    st = ym_receive(&s_ym_io, &sink, &cfg, &file);

    if(st == FL_OK)
    {
        out_str("\r\n  received ");
        out_dec(file.size);
        out_str(" bytes\r\n");
        st = fl_boot_register_image(file.size, fl_staging_crc32(&stg));
        print_status(st, "register image");
        if(st == FL_OK)
        {
            out_str("  image verified, use [3] to install\r\n");
        }
        return;
    }
    print_status(st, "download");

}

static void cmd_info(void)
{
    const fl_info_record_t *rec = fl_boot_info();

    out_str("\r\n  --- partitions ---\r\n");
    out_str("  BL      ");   out_hex(MCU_FLASH_START_ADDRESS); out_str(" - "); out_hex(BL_FLASH_END_ADDRESS); out_str("\r\n");
    out_str("  INFO    ");   out_hex(MCU_INFO_PAGE_START_ADDRESS); out_str(" - "); out_hex(BL_INFO_PAGE_END_ADDRESS);
    out_str("  ("); out_dec((uint32_t)FL_INFO_PAGE_COUNT); out_str(" pages x "); out_dec((uint32_t)BL_INFO_PAGE_ERASE_SIZE); out_str("B)\r\n");
    out_str("  APP_A   ");   out_hex(MCU_APP_START_ADDRESS); out_str(" - "); out_hex(APP_A_END_ADDRESS); out_str("\r\n");
    out_str("  APP_B   ");   out_hex(MCU_BUFFER_START_ADDRESS); out_str(" - "); out_hex(APP_B_END_ADDRESS);
    out_str((MCU_BUFFER_REGION == FL_REGION_EXT) ? "  (external)\r\n" : "\r\n");
}

// 将BUFFER区的固件搬运到APP区
static void cmd_install(void)
{
    fl_status_t st;

    proto_progress_reset();
    out_str("\r\n  installing...\r\n");
    st = fl_boot_apply_update();
    out_str("\r\n");
    print_status(st, "install");
    if(st == FL_OK)
    {
        out_str("  APP_A is ready, reboot or use [5]\r\n");
    }
}

// 将暂存区的固件清除
static void cmd_erase_staging(void)
{
    fl_status_t st = fl_boot_erase_staging();

    print_status(st, "erase staging");
}

static void cmd_boot_app(void)
{
    if(!fl_info_valid())
    {
        out_str("\r\n  no image\r\n");
        return;
    }
    (void)fl_boot_reset_boot_tries();
    if(!fl_boot_app_callable())
    {
        out_str("\r\n  APP_A is not bootable\r\n");
        return;
    }
    out_str("\r\n  jumping to APP_A ...\r\n");
    fl_boot_jump();
}

static void cmd_factory_reset(void)
{
    fl_status_t st;

    out_str("\r\n  erase info page and staging, continue? [y/N] ");
    {
        int c = in_ch(5000U);
        if((c != 'y') && (c != 'Y'))
        {
            out_str("\r\n  cancelled\r\n");
            return;
        }
    }
    st = fl_boot_factory_reset();
    print_status(st, "factory reset");
}

void fl_proto_init(void)
{
    fl_boot_set_progress_cb(proto_progress);
}

void fl_proto_boot_window(uint32_t window_ms)
{
    uint32_t start = fl_port_tick_ms();

    out_str("\r\n  press any key to enter bootloader (");
    out_dec(window_ms);
    out_str(" ms)...\r\n");

    while((fl_port_tick_ms() - start) < window_ms)
    {
        int c = in_ch(10U);
        if(c >= 0)
        {
            return 1;
        }
        fl_port_wdg_feed();
    }
    return 0;
}

void fl_proto_run(void)
{
    print_banner();
    print_menu();

    for(;;)
    {
        int c = in_ch(1000U);

        fl_port_wdg_feed();
        if(c < 0)
        {
            continue;
        }
        out_str("\r\n");

        switch (c) {
        case '1': cmd_download();       break;
        case '2': cmd_info();           break;
        case '3': cmd_install();        break;
        case '4': cmd_erase_staging();  break;
        case '5': cmd_boot_app();       break;
        case '6': cmd_factory_reset();  break;
        case '?': break;
        default:
            out_str("  unknown command\r\n");
            break;
        }
        print_menu();
    }
}

