/** @file
 * @brief 内核里的地址、寄存器和陷阱帧。汇编按相同的字节偏移读写这份现场。
 */

#ifndef REFERENCE_KERNEL_H
/** @brief 同一编译单元只需一份内核公共声明和内联函数定义。 */
#define REFERENCE_KERNEL_H

#include <oslab/framework.h>
#include <oslab/judge.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/** @brief 关闭当前 hart 的 S 态中断，保留 sstatus 中的其他位。 */
static inline void irq_off(void) {
    /* 立即数 2 只选中第 1 位 SIE，sie 寄存器里各中断源的使能位仍保留。 */
    __asm__ volatile("csrci sstatus, 2" ::: "memory");
}

/** @brief 关中断，等串口发完最后一位，再请求固件关机。固件若返回就留在等待循环。 */
_Noreturn void kernel_shutdown(void);

/**
 * @brief 把内核无法继续运行的原因写到串口并关机，调用后不会返回。
 * @param message 以零结尾的内核字符串，在输出完成前须保持可读。
 */
_Noreturn void kernel_fail(const char *message);

/**
 * @brief 按长度输出一段内核数据，允许其中包含零字节。
 * @param bytes 可供内核读取的缓冲区。
 * @param length 要发送的字节数。
 */
void uart_write(const void *bytes, size_t length);

/** @brief trap.S 在内核栈上留出 304 字节。37 个双字共 296 字节，末尾补齐到 16 字节的倍数。 */
struct trap_frame {
    uint64_t x[32], /**< x[n] 在偏移 8n。x2 保存被打断的 sp，x5 保存 t0。 */
        sstatus,    /**< +256。第 8 位 SPP 为 1 表示来自 S 态，为 0 表示来自 U 态。 */
        sepc,       /**< +264。sret 恢复的指令地址，时钟中断返回时保持原值。 */
        scause,     /**< +272。最高位为 1 表示中断，为 0 表示同步异常。其余位是原因码。 */
        stval,      /**< +280。例如，缺页时可在这里找到出错地址。 */
        kernel_sp;  /**< +288。仅运行 S 态代码，汇编将这一格置零。 */
} __attribute__((aligned(16)));

/* 和 trap.S 中的 sd、ld 对照。只看总大小，发现不了两个字段写反了。 */
_Static_assert(offsetof(struct trap_frame, sstatus) == 256, "sstatus 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, sepc) == 264, "sepc 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, scause) == 272, "scause 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, stval) == 280, "stval 的偏移须与汇编一致");
_Static_assert(offsetof(struct trap_frame, kernel_sp) == 288, "kernel_sp 的偏移须与汇编一致");
_Static_assert(sizeof(struct trap_frame) == 304, "陷阱帧须与汇编一致");

/**
 * @brief 读取本 hart 可见的 time 计数器，本机每毫秒走 10000 拍。
 * @return 采样时的 64 位绝对拍数，每拍 100 纳秒。
 */
static inline uint64_t ticks_now(void) {
    uint64_t n;
    /* rdtime 读取的是持续运行的硬件计数器，即使还没打开时钟中断也会增加。 */
    __asm__ volatile("rdtime %0" : "=r"(n));
    return n;
}

/** @brief 把 stvec 指向汇编入口。先安装入口，再允许时钟中断。 */
void trap_install(void);

/**
 * @brief 取得自本次启动以来分派函数已处理的时钟中断次数。
 * @return 软件计数，从 0 起。本次练习收到第 3 次后停止预约。
 */
unsigned clock_count(void);

/**
 * @brief 根据普通页池中的页地址计算高半区映射。调用者须确保有权使用该页。
 * @param pa 页对齐的物理字节地址。
 * @return 返回对应的内核指针，归还物理页后停止使用。超出页池或未对齐则返回 NULL。
 */
void *kernel_ptr(uintptr_t pa);

#endif
