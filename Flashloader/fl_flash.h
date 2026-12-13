#ifndef __FL_FLASH_H__
#define __FL_FLASH_H__

#include <stdint.h>
#include <stddef.h>

#include "fl_type.h"
#include "config.h"     /* fl_region_t、MCU_BUFFER_REGION 等布局宏 */

typedef struct
{
    uint32_t start; //区域起始地址
    uint32_t size;  //区域容量
    //flash相关驱动的初始化配置
    fl_status_t (*init)(void);
    //从addr为起始地址的flash中读取len长度数据
    fl_status_t (*read)(uint32_t addr, void *buf, uint32_t len);
    //写入len长度数据到addr
    fl_status_t (*write)(uint32_t addr, const void *buf, uint32_t len);
    //以len为单位擦除该片区数据
    fl_status_t (*erase)(uint32_t addr, uint32_t len);
    //返回包含该地址的最小擦除单位（0 表示无法获取）
    uint32_t (*erase_size)(uint32_t addr);   

}fl_flash_drv_t;

/**
 * @brief 绑定 fl_port_flash_drv() 提供的驱动并初始化，返回首个失败状态
 * 
 */
fl_status_t fl_flash_init(void);

/**
 * @brief 获取区域驱动，未实现则返回NULL
 * 
 * @param region 
 * @return const fl_flash_drv_t* 
 */
const fl_flash_drv_t *fl_flash_drv(fl_region_t region);

/**
 * @brief 检查区域是否存在
 * 
 * @param region 
 * @return int 
 */
int fl_flash_present(fl_region_t region);

/**
 * @brief 读取flash内数据
 * 
 * @param region 
 * @param addr      读取的数据的起始地址
 * @param buf       数据输出
 * @param len       数据长度
 * @return fl_status_t 
 */
fl_status_t fl_flash_read(fl_region_t region, uint32_t addr, void *buf, uint32_t len);

/**
 * @brief 将数据写入flash中
 * 
 * @param region 
 * @param addr      要写的数据的目标初始地址
 * @param buf       即将写入的数据
 * @param len       数据长度
 * @return fl_status_t 
 */
fl_status_t fl_flash_write(fl_region_t region, uint32_t addr, const void *buf, uint32_t len);

/**
 * @brief 获取包含addr的擦除单位的大小；如果区域不存在则返回0
 * 
 * @param region 
 * @param addr 地址参数
 * @return uint32_t 
 */
uint32_t fl_flash_erase_size(fl_region_t region, uint32_t addr);

/**
 * @brief 按区域内各擦除单位逐页擦除 [addr, addr+len)。
 * 
 * @param region 
 * @param addr      需要擦除页的起始地址 @note addr 必须落在擦除边界
 * @param len       需要擦除页的长度 @note len 必须是整数个擦除单位
 * @return fl_status_t 
 */
fl_status_t fl_flash_erase(fl_region_t region, uint32_t addr, uint32_t len);

/**
 * @brief 判断 [addr, addr+len) 是否完全落在区域内
 * 
 * @param region 
 * @param addr      
 * @param len 
 * @return fl_status_t 
 */
fl_status_t fl_flash_range_ok(fl_region_t region, uint32_t addr, uint32_t len);

#endif