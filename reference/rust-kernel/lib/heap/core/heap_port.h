/** @file
 * @brief 课程平台只运行一个 hart。修改空闲链表时临时关闭 S 态中断，
 * 避免时钟中断在链表只改到一半时又来分配内存。
 * 汇编的 memory 约束阻止编译器把访存移出临界区。多 hart 还需额外的互斥措施。
 */
#ifndef OSLAB_HEAP_PORT_H
#define OSLAB_HEAP_PORT_H

#include <stdint.h>

/** @brief sstatus 的第 1 位 SIE。掩码值为 2，单独读写它不会改变其他状态位。 */
#define OSLAB_SSTATUS_SIE ((uintptr_t)1U << 1)

#if defined(__riscv) && (__riscv_xlen == 64)

/**
 * @brief 读出原来的 SIE，再关闭本核的 S 态中断。
 * @return 只保留 `sstatus` 的第 1 位。中断原先关闭返回 0，原先开启返回 2。将这个值留给配对的恢复操作。
 * @note S 态下用一条 `csrrc` 读出旧值并清除 SIE。嵌套进入时，每一层分别保留自己的返回值。
 */
static inline uintptr_t oslab_heap_irq_save_disable(void)
{
    uintptr_t prior;
    uintptr_t mask = OSLAB_SSTATUS_SIE;
    /* 用一条指令读取旧值并清除掩码位，避免时钟中断插入这两个动作之间。 */
    __asm__ volatile("csrrc %0, sstatus, %1"
                     : "=r"(prior)
                     : "r"(mask)
                     : "memory");
    return prior & OSLAB_SSTATUS_SIE;
}

/**
 * @brief 离开堆的临界区，仅恢复 SIE，不覆盖其他状态位。
 * @param[in] saved_sie 本层 oslab_heap_irq_save_disable() 的原返回值，0 保持关闭，2 恢复开启。不要用布尔值 1 表示开启。
 * @pre 从保存到恢复之间保持 SIE 关闭。嵌套的临界区从最内层开始退出。
 */
static inline void oslab_heap_irq_restore(uintptr_t saved_sie)
{
    /* 若分配发生在中断处理过程中，进来时 SIE 已经是 0。离开时也得保持关闭。 */
    if ((saved_sie & OSLAB_SSTATUS_SIE) != 0U) {
        uintptr_t mask = OSLAB_SSTATUS_SIE;
        __asm__ volatile("csrs sstatus, %0" : : "r"(mask) : "memory");
    } else {
        /* 进入时就关着中断，无需改寄存器。空汇编的 memory 约束仍阻止编译器把访存移过边界。 */
        __asm__ volatile("" : : : "memory");
    }
}

#else
#error "kernel heap interrupt discipline requires RV64"
#endif

#endif
