/** @file
 * @brief 把字节交给串口，把关机请求交给固件。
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

#endif
