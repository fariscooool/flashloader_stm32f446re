#ifndef __FL_TYPE_H__
#define __FL_TYPE_H__

/**
 * @brief 统一返回码，约定：0 成功，负数为错误
 * 
 */
typedef enum {
    FL_OK = 0,
    FL_ERR = -1,        /* 通用错误 */
    FL_EBUSY = -2,
    FL_ETIMEOUT = -3,
    FL_EINVAL = -4,     /* 参数/对齐错误 */
    FL_ENOTSUP = -5,    /* 硬件不支持（例如没有外部 flash） */
    FL_EIO = -6,        /* flash 读写擦失败 */
    FL_ECRC = -7,       /* 校验失败 */
    FL_EFULL = -8,      /* 目标分区装不下 */
    FL_EABORT = -9,     /* 被远端的 CAN CAN 中止 */
    FL_ENOIMG = -10,    /* 没有可启动的镜像 */
    FL_EBADSTATE = -11  /* 状态机不允许该操作 */
} fl_status_t;


#define FL_ARRAY_SIZE(a)    (sizeof(a) / sizeof((a)[0]))
#define FL_UNUSED(x)        ((void)(x))

#endif
