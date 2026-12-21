/** @file
 * @brief 时钟打断 S 态的代码。我们只改计数和下一次中断的时刻，sepc 留给 sret 原样用。
 */

#include "kernel.h"

/** @brief trap.S 提供的硬件入口。按寄存器编号保存现场，调用分派函数，再按帧中指定的位置 sret。 */
extern void oslab_trap_entry(void);

/**
 * @brief 核对来自 S 态的时钟中断并更新计数，来源不符或固件设置失败就停机。
 * @param frame 汇编保存在内核栈上的现场。这里只读，保留原 sepc。
 */
void oslab_trap_dispatch(struct trap_frame *frame);

/** @brief 每收到一次 S 态时钟中断加一。volatile 让主循环每次都重新读这个共享计数。 */
static volatile unsigned ticks;

/** @brief 把 stvec 指向汇编入口。先安装入口，再允许时钟中断。 */
void trap_install(void) {
    /* 入口按 4 字节对齐，stvec 最低两位为零，时钟中断会直接进入这个地址。 */
    __asm__ volatile("csrw stvec, %0" ::"r"(oslab_trap_entry) : "memory");
}

/**
 * @brief 每次都重新读取可能刚被中断更新的计数。
 * @return 本次启动以来已处理的 S 态时钟中断次数，从 0 起计。
 */
unsigned clock_count(void) {
    /* 每次调用都读 volatile 计数。主循环等待期间，只有中断处理函数会增加它。 */
    return ticks;
}

/**
 * @brief 核对来自 S 态的时钟中断并更新计数，来源不符或固件设置失败就停机。
 * @param frame 汇编保存在内核栈上的现场。这里只读，保留原 sepc。
 */
void oslab_trap_dispatch(struct trap_frame *frame) {
    if (!(frame->sstatus & 0x100u) || frame->scause != ((UINT64_C(1) << 63) | 5))
        kernel_fail("预期在 S 态收到时钟中断");
    /* 前两次各在约 1 毫秒后再来一次。第 3 次将期限推到最大值，保留 sepc 原值。 */
    ++ticks;
    uint64_t next = ticks < 3 ? ticks_now() + 10000 : UINT64_MAX;
    if (oslab_sbi_time_set_timer(next).error)
        kernel_fail("TIME 设置失败");
}
