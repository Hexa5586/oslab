/** @file
 * @brief 用户程序有自己的栈。陷入内核以后，还有另一份栈要随任务一起保留。
 */

#ifndef REFERENCE_TASK_H
/** @brief 防止同一编译单元经不同头文件重复定义任务结构。 */
#define REFERENCE_TASK_H

#include "kernel.h"
#include "memory.h"

/** @brief 同时保留的任务槽数上限。已退出、还在等 join 的任务仍占一槽。 */
#define TASK_CAPACITY 4

/** @brief ELF 装载成功后交给任务的资源和初始用户寄存器值。由回收任务的一方释放地址空间。 */
struct loaded_program {
    Space *space;   /**< 拥有用户映射的私有地址空间，不能在程序运行中销毁。 */
    uint64_t entry, /**< 第一条用户指令的虚拟地址，指向 ELF 中可执行的文件内容。 */
        sp,         /**< 初始用户栈指针，按 16 字节对齐，指向 argc。 */
        argc;       /**< 传给 a0 的参数个数。argv 指针表从 sp + 8 开始。 */
};

/**
 * @brief 检查 ELF，创建私有映射并写好用户栈。中途失败会收回已分配的页。
 * @param elf 调用期间可读的内核文件缓冲区。
 * @param length 文件的实际字节数。
 * @param argc 包含程序名在内的参数个数，无参时为 0。
 * @param args 由内核提供的参数描述符数组，argc 为 0 时可为 NULL。
 * @param out 成功后接收程序和地址空间，失败时保持原值。
 * @return 成功返回 0，格式、参数或内存操作出错返回负错误码。
 */
int elf_load(const uint8_t *elf, size_t length, size_t argc, const struct oslab_argument *args,
             struct loaded_program *out);

/**
 * @brief 先找空槽、装好程序，完成可选的前台交接后才放入就绪队列。
 * @param elf 调用期间可读的内核 ELF 缓冲区。
 * @param length 文件的实际字节数。
 * @param argc 参数个数，0 表示无参数。
 * @param args 内核参数表，按长度借用到装载结束，argc 为 0 时可为 NULL。
 * @param joinable 为真时保留退出任务等 join，否则允许调度器自动回收。
 * @param commit 可为 NULL。否则入队前以候选任务号和 ctx 调用一次，返回非零则撤销装载。
 * @param ctx 原样交给 commit 的上下文，只需在回调期间有效。
 * @param out 接收非零任务号。非空时先清零，失败不留下可用的号。
 * @return 成功返回 0，槽满、编号耗尽、装载或回调失败返回负错误码。
 */
int task_create_program(const uint8_t *elf, size_t length, size_t argc,
                        const struct oslab_argument *args, bool joinable,
                        int (*commit)(uint64_t, void *), void *ctx, uint64_t *out);

/**
 * @brief 取得正在占用处理器的任务号。
 * @return 本次启动内唯一的正整数。控制权在内核调用者手中时返回 0。
 */
uint64_t task_current_id(void);

/**
 * @brief 为当前任务的系统调用借用地址空间。
 * @return 任务正在运行时返回其空间，否则返回 NULL。借用者不得销毁它。
 */
Space *task_current_space(void);

/**
 * @brief 判断能否以某个任务的身份继续操作。
 * @param id 要核对的任务号。
 * @return 就绪、运行或阻塞时为真。不存在或已退出时为假，即使尚未 join。
 */
bool task_live(uint64_t id);

/**
 * @brief 检查任务是否正在就绪队列中等待调度。
 * @param id 要查找的任务号。
 * @return 仅 RUNNABLE 为真。已经在运行、尚未唤醒、已退出或查无此号均为假。
 */
bool task_runnable(uint64_t id);

/**
 * @brief 挂起已登记的接收者，待它被唤醒并重新获得处理器才返回。
 * @param queue 等待的队列号。mq.c 已保存队列和接收者的对应关系，这里只记等待原因。
 */
void task_block_queue(uint64_t queue);

/** @brief 把当前任务标成等待标准输入并切走。返回后还要重新检查输入归属和可读字节。 */
void task_block_input(void);

/**
 * @brief 尝试让消息接收者回到队尾，不立即切换处理器。
 * @param id 接收者任务号。无此任务或它已不在等队列时忽略。
 */
void task_wake(uint64_t id);

/**
 * @brief 判断是否需要定期轮询串口。
 * @return 至少一个任务因等待标准输入而阻塞时为真。
 */
bool task_has_input_waiters(void);

/**
 * @brief 按任务号唤醒标准输入读者，使它能取字节或发现前台已经易主。
 * @param id 等待读取的任务号。只唤醒仍因输入而阻塞的任务。
 */
void task_wake_input(uint64_t id);

/** @brief 把当前任务排到队尾并切回调度器。即使队中只有自己，也等再次被选中才返回。 */
void task_yield_current(void);

/**
 * @brief 保存退出结果并永久交出处理器。换回调用者的栈后才能回收本任务。
 * @param status 正常退出码，或 128 加同步异常码的低八位。
 * @param reason 正常退出为 1，用户异常为 2，供 join 区分状态的来源。
 */
_Noreturn void task_exit_current(int32_t status, uint32_t reason);

/** @brief 处理这一拍已到期的睡眠和串口轮询。时间片用尽时先记下请求，等返回 U 态前再轮换。 */
void task_timer(void);

/**
 * @brief 按用户指定的秒和纳秒暂停当前任务，非零时长向上取整到整拍。
 * @param frame a0 指向 16 字节请求，a1 为可写的剩余时间地址或 0。两者都是用户地址。
 * @return 成功返回 0。地址、时长或换算有误时返回负错误码，不阻塞也不写回。
 */
int64_t task_sleep(struct trap_frame *frame);

/**
 * @brief 检查即将恢复的特权级。时间片到期且准备回 U 态时，先让出处理器。
 * @param frame trap.S 尚未恢复的陷阱帧，sstatus 的 SPP 位为 0 表示返回用户态。
 */
void task_before_user_return(struct trap_frame *frame);

/**
 * @brief 检查单独执行用户代码所用的静态保存区。
 * @return 从借出现场到汇编返回并写好结果这段时间为真。
 */
bool user_running(void);

/**
 * @brief 只接手当前同步调用从 U 态带回的陷阱。
 * @param frame 汇编保存的现场，可改写为继续执行的用户帧或返回调用者的内核帧。
 * @return 已处理为真。来源不符或不识别的中断返回假，留给分派函数。
 */
bool user_handle_trap(struct trap_frame *frame);

/**
 * @brief 在指定的根页表上同步运行用户代码。返回前恢复调用者的页表和寄存器。
 * @param root 页对齐的物理根表地址，须保留内核代码、栈和静态区映射。
 * @param entry 用户区内的起始虚拟地址，按 2 字节对齐。
 * @param sp 初始用户栈指针，16 字节对齐，可等于 USER_HIGH。
 * @param out 可写的结束结果。仅进入过用户态才写入，正常退出的原因为 1，出错为 2。
 * @return 完成执行返回 0，包括用户异常。参数错误返回 -OSLAB_EINVAL，重入返回 -OSLAB_EBUSY。
 */
int user_execute_root(uint64_t root, uint64_t entry, uint64_t sp,
                      struct oslab_user_result *out);
#endif
