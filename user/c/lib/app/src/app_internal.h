/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_APP_INTERNAL_H
#define OSLAB_APP_INTERNAL_H

#include <stdint.h>

/**
 * @brief 按课程用户 ABI 执行一次系统调用。仅供文件与启动程序的包装函数使用。
 * @param[in] number 放入 a7 的系统调用号。此处使用文件的创建、删除、读取、写入或 `OSLAB_SYS_SPAWN`。
 * @param[in] a0 文件名或程序名的用户地址，指向 1 到 48 字节的合法名称。
 * @param[in] a1 名称的实际字节数，1 到 48，不含结尾零。
 * @param[in] a2 读写文件时是数据区的用户地址。启动程序时是额外参数数组的用户地址。其余调用传 0。
 * @param[in] a3 读文件传可写容量，写文件传正文长度，单位都是字节。启动程序传含程序名的参数个数，1 到 32。其余传 0。
 * @param[in] a4 启动程序传调用者用于接收完成通知的空队列编号。文件操作传 0。
 * @return 将返回时的 a0 按 64 位有符号整数读出。成功值的含义由对应接口规定，失败返回负错误码。
 */
int64_t oslab_app_invoke(uint64_t number, uint64_t a0, uint64_t a1,
                         uint64_t a2, uint64_t a3, uint64_t a4);

#endif
