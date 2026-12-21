/** @file
 * @brief 陷阱入口用这些函数处理串口调用。
 */

#ifndef REFERENCE_SERVICES_H
#define REFERENCE_SERVICES_H
#include "task.h"

/**
 * @brief 把当前任务提供的字节全部发往串口。验证整段源缓冲区后才发送第一批。
 * @param fd 标准输出 1 或标准错误 2。
 * @param address 用户源地址，长度为 0 时不访问。
 * @param count 要写出的字节数。
 * @return 成功返回 count，描述符错误返回 -EBADF，用户地址无效返回负错误码。
 */
int64_t write_output(uint64_t fd, uint64_t address, size_t count);

/**
 * @brief 由前台任务读取串口。非空请求在没有可读字节时阻塞，换人会使原请求失败。
 * @param fd 只接受标准输入 0。
 * @param address 用户目的地址，须能容纳整个请求。
 * @param count 缓冲区容量，单位为字节。0 只检查身份，不取走输入。
 * @return 成功返回实际读取的 1 字节或零长度请求的 0，身份、描述符或地址无效时返回负错误码。
 */
int64_t read_input(uint64_t fd, uint64_t address, size_t count);
#endif
