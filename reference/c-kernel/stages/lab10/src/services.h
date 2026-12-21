/** @file
 * @brief 文件和队列处理各自的系统调用。spawn 和任务退出还要一起维护前台归属和完成通知。
 */

#ifndef REFERENCE_SERVICES_H
#define REFERENCE_SERVICES_H
#include "kernel.h"
#include "memory.h"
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

/**
 * @brief 按名装载程序，预约子任务的退出通知并交出前台。
 * @param frame 当前任务陷阱帧，a0、a1 指定程序名和字节数，a2、a3 指定额外参数数组和含程序名的总项数，a4 指定完成队列。
 * @return 返回新任务号，失败时返回负错误码，标准输入仍归原任务。
 */
int64_t spawn(struct trap_frame *frame);

/**
 * @brief 按当前任务的文件系统调用访问已挂载的 MiniFS 镜像。
 * @param frame 保存调用号 a7 和参数 a0 到 a3，枚举传槽号，其他操作按名称定位文件。
 * @return 读返回文件字节数，枚举返回下一位置或 0，其余操作成功返回 0。失败返回负错误码。
 */
int64_t minifs_syscall(struct trap_frame *frame);

/**
 * @brief 按当前任务的身份操作消息队列。发送不阻塞，空队列上的接收可能阻塞。
 * @param frame 保存调用号 a7、已有队列号 a0 和收发缓冲区的用户地址 a1。
 * @return 创建成功返回新队列号，其他操作成功返回 0，失败返回负错误码。
 */
int64_t mq_syscall(struct trap_frame *frame);

/**
 * @brief 只检查父任务是否可以预约该队列，程序尚未装好时不占用队列。
 * @param owner 准备收取通知的父任务号。
 * @param queue 父任务创建的空队列号。
 * @return 可用返回 0。队列号错误、非创建者、队列非空或父任务已有预约时返回负错误码。
 */
int mq_validate_completion(uint64_t owner, uint64_t queue);

/**
 * @brief 为一个子任务预留整条队列，直到通知被领走或队列被删掉。
 * @param owner 父任务号。
 * @param queue 由该父任务持有的空队列号。
 * @param child 已就绪或装载完成、准备入队的子任务号。
 * @return 成功返回 0，队列不可用或子任务已有预约时返回负错误码，原预约不变。
 */
int mq_reserve_completion(uint64_t owner, uint64_t queue, uint64_t child);

/**
 * @brief 在子任务交还前台时寻找仍保留预约的父任务。
 * @param child 即将退出的子任务号。
 * @return 找到返回父任务号，未预约或已取消返回 0，表示清空前台。
 */
uint64_t mq_foreground_parent(uint64_t child);

/**
 * @brief 孩子退出时投递一次结果，可唤醒一名接收者。未预约或预约已取消时不投递。
 * @param child 退出的子任务号。
 * @param status 正常退出状态的低 8 位，用户异常终止时为 -1。
 * @param reason 完成原因，用来区分主动退出和用户异常。
 */
void mq_complete_task(uint64_t child, int32_t status, uint32_t reason);

/**
 * @brief 撤掉退出者在各队列中的等待，销毁它创建的队列并唤醒仍在等待的接收者。
 * @param id 刚退出的任务号。其他任务创建的队列继续保留。
 */
void mq_task_exit(uint64_t id);

/**
 * @brief 把本次启动的可写 MiniFS 镜像挂为根。格式错误时报告内核错误，成功后所有任务共享此根。
 */
void services_mount_course(void);
#endif
