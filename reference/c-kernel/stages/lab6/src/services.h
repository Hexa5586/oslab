/** @file
 * @brief 陷阱入口用这些函数处理串口调用。
 */

#ifndef REFERENCE_SERVICES_H
#define REFERENCE_SERVICES_H
#include "task.h"
#include "memory.h"

/**
 * @brief 把当前任务提供的字节全部发往串口。验证整段源缓冲区后才发送第一批。
 * @param fd 标准输出 1 或标准错误 2。
 * @param address 用户源地址，长度为 0 时不访问。
 * @param count 要写出的字节数。
 * @return 成功返回 count，描述符错误返回 -EBADF，用户地址无效返回负错误码。
 */
int64_t write_output(uint64_t fd, uint64_t address, size_t count);
#endif
