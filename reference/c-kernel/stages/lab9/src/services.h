/** @file
 * @brief 文件和队列各自解释系统调用参数。任务退出时，队列还要清理等待关系。
 */

#ifndef REFERENCE_SERVICES_H
#define REFERENCE_SERVICES_H
#include "kernel.h"
#include "memory.h"
#include "task.h"

/**
 * @brief 按当前任务的身份操作消息队列。发送不阻塞，空队列上的接收可能阻塞。
 * @param frame 保存调用号 a7、已有队列号 a0 和收发缓冲区的用户地址 a1。
 * @return 创建成功返回新队列号，其他操作成功返回 0，失败返回负错误码。
 */
int64_t mq_syscall(struct trap_frame *frame);

/**
 * @brief 撤掉退出者在各队列中的等待，销毁它创建的队列并唤醒仍在等待的接收者。
 * @param id 刚退出的任务号。其他任务创建的队列继续保留。
 */
void mq_task_exit(uint64_t id);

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

/**
 * @brief 按当前任务的文件系统调用访问已挂载的 MiniFS 镜像。
 * @param frame 保存调用号 a7 和参数 a0 到 a3，枚举传槽号，其他操作按名称定位文件。
 * @return 读返回文件字节数，枚举返回下一位置或 0，其余操作成功返回 0。失败返回负错误码。
 */
int64_t minifs_syscall(struct trap_frame *frame);
#endif
