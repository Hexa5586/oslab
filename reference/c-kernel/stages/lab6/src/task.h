/** @file
 * @brief 用户程序有自己的栈。陷入内核以后，还有另一份栈要随任务一起保留。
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
 * @brief 取得正在占用处理器的任务号。
 * @return 本次启动内唯一的正整数。控制权在内核调用者手中时返回 0。
 */
uint64_t task_current_id(void);

/** @brief 把处理器交回内核调用者。再次运行此任务时，从这里继续返回。 */
void task_yield_current(void);

/**
 * @brief 保存退出结果并永久交出处理器。换回调用者的栈后才能回收本任务。
 * @param status 正常退出码，或 128 加同步异常码的低八位。
 * @param reason 正常退出为 1，用户异常为 2，供 join 区分状态的来源。
 */
_Noreturn void task_exit_current(int32_t status, uint32_t reason);
#endif
