/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_SYSCALL_H
#define OSLAB_SYSCALL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 睡眠时长共 16 字节。纳秒部分取 0 到 999999999。 */
struct oslab_sys_timespec {
  int64_t tv_sec;
  int64_t tv_nsec;
};

/**
 * @brief 读取已经到达的串口字节。没有数据时让出处理器，有数据就能返回。
 * @param[in] fd 只接受 0（标准输入），且调用者须拥有标准输入，否则返回 `-9`。
 * @param[out] buffer 用户缓冲区，必须能写入请求的全部字节。只覆盖实际读到的部分，不补末尾的零。
 * @param[in] count 最多读取的字节数，范围从 0 到缓冲区的可写长度。输入归属和描述符有效时，传 0 立即返回 0。
 * @return 成功返回实际字节数，可能小于 `count`。零字节也是数据。失败返回负错误码，等待时失去输入返回 `-9`。
 */
int64_t oslab_sys_read(int32_t fd, void *buffer, uint64_t count);
/**
 * @brief 向串口发送一段用户数据。开始发送前检查整个源区。
 * @param[in] fd 1 代表标准输出，2 代表标准错误，其他值返回 `-9`。
 * @param[in] buffer 用户缓冲区。按长度发送，遇到零字节也照常输出。
 * @param[in] count 要写的字节数，范围从 0 到缓冲区的可读长度，没有一页的限制。描述符有效时传 0 立即返回 0。
 * @return 返回实际写出的字节数。只写出一部分时从第一个没写出的字节继续，失败返回负错误码。
 */
int64_t oslab_sys_write(int32_t fd, const void *buffer, uint64_t count);
/**
 * @brief 结束当前用户程序，机器继续运行。调用不返回。
 * @param[in] status 正常任务退出时可传任意 32 位有符号数，回收任务和完成通知只交付低 8 位，即 0 到 255。
 * @note 在 `oslab_space_execute` 的同步练习中，合法值是 0 到有符号 32 位整数的最大值，结果保留完整的值。负数算用户故障。
 */
void oslab_sys_exit(int32_t status) __attribute__((noreturn));
/**
 * @brief 按相对时长睡眠。普通时钟抢占不会中止这次睡眠。
 * @param[in] request 可读的 16 字节时长。秒数非负，纳秒部分为 0 到 999999999。两项都为 0 时立即成功。
 * @param[out] remainder 可传空指针。非空时提供可写的 16 字节对象。仅在支持且实际发生睡眠中断时接收剩余时长。
 * @return 到期返回 0。时长非法返回 `-22`，计算期限溢出返回 `-75`，若中断睡眠则返回 `-4`。
 */
int64_t oslab_sys_sleep(const struct oslab_sys_timespec *request,
                        struct oslab_sys_timespec *remainder);
/**
 * @brief 主动让出处理器，保持就绪，不等待特定事件。
 * @return 再次运行本任务时返回 0。
 */
int64_t oslab_sys_yield(void);

#ifdef __cplusplus
}
#endif

#endif
