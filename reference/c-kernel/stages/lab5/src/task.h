/** @file
 * @brief 任务从 ELF 得到自己的地址空间、第一条指令和用户栈。
 */

#ifndef REFERENCE_TASK_H
/** @brief 防止同一编译单元经不同头文件重复定义任务结构。 */
#define REFERENCE_TASK_H

#include "memory.h"

/** @brief ELF 装载成功后交给任务的资源和初始用户寄存器值。由回收任务的一方释放地址空间。 */
struct loaded_program {
    Space *space;   /**< 拥有用户映射的私有地址空间，不能在程序运行中销毁。 */
    uint64_t entry, /**< 第一条用户指令的虚拟地址，指向 ELF 中可执行的文件内容。 */
        sp;         /**< 初始用户栈指针，按 16 字节对齐，指向 argc。 */
};

/**
 * @brief 检查 ELF，创建私有映射并写好用户栈。中途失败会收回已分配的页。
 * @param elf 调用期间可读的内核文件缓冲区。
 * @param bytes 文件的实际字节数。
 * @param out 成功后接收程序和地址空间，失败时保持原值。
 * @return 成功返回 0，格式、参数或内存操作出错返回负错误码。
 */
int elf_load(const uint8_t *elf, size_t bytes, struct loaded_program *out);

/**
 * @brief 为当前任务的系统调用借用地址空间。
 * @return 任务正在运行时返回其空间，否则返回 NULL。借用者不得销毁它。
 */
Space *task_current_space(void);

/**
 * @brief 为正在运行的 ELF 程序处理 exit 以外的调用。
 * @param frame 用户陷阱帧，a7 为调用号，a0 至 a2 为 write 的参数。
 * @return 成功返回写出的字节数，失败返回负错误码，未知调用返回 -OSLAB_ENOSYS。
 */
int64_t user_syscall(struct trap_frame *frame);

/**
 * @brief 借用同步入口执行无参数 ELF，按任务约定整理退出状态。
 * @param root 任务私有根页表的物理地址，运行期间保持有效。
 * @param entry 已装载的用户入口虚拟地址。
 * @param sp 指向 argc 的用户栈地址，sp + 8 处是空的 argv 表。
 * @param out 成功时写入低八位退出码或 128 加异常码低八位，并写入原因。
 * @return 执行完成返回 0。保存区占用或参数错误时返回负错误码，保留原结果。
 */
int user_execute_task_root(uint64_t root, uint64_t entry, uint64_t sp,
                           struct oslab_user_result *out);
#endif
