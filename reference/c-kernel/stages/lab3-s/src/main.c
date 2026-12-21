/** @file
 * @brief 在 S 态打断一个循环三次。开中断前先装好陷阱入口。
 */

#include "kernel.h"

/** @brief 按内存顺序把一段字节送到串口。
 * @param bytes 至少有 length 字节可读的缓冲区，遇到零字节仍继续。
 * @param length 要发送的字节数，传 0 时不读取缓冲区。
 */
void uart_write(const void *bytes, size_t length) {
    /* 用字节指针前进，循环次数由长度决定，内容无需以零结尾。 */
    const uint8_t *p = bytes;
    for (size_t i = 0; i < length; i++)
        oslab_uart_put(p[i]);
}

/** @brief 轮询发送保持寄存器，有位置后放入一个字节。
 * @param byte 原样写给设备的 8 位值。返回时线路上可能仍在发送前一个字节。
 */
void oslab_uart_put(uint8_t byte) {
    volatile uint8_t *uart = (volatile uint8_t *)(uintptr_t)OSLAB_UART0_BASE;
    /* 偏移 5 是线路状态寄存器。第 5 位为 1，允许再写一个字节。 */
    while ((uart[5] & 0x20) == 0)
        __asm__ volatile("nop");
    uart[0] = byte;
}

/** @brief 查询一次线路状态，有数据才读接收寄存器。
 * @return 取出的字节值为 0 至 255。没有新字节时返回 -1，不在这里等待。
 */
int32_t oslab_uart_try_get(void) {
    volatile uint8_t *uart = (volatile uint8_t *)(uintptr_t)OSLAB_UART0_BASE;
    /* 第 0 位为 1 才读偏移 0。读一次就取走一个字节。 */
    return (uart[5] & 1) != 0 ? (int32_t)uart[0] : -1;
}

/** @brief 阻塞到保持寄存器和移位寄存器都空。最后几位抵达线路之前不能请求关机。 */
void oslab_uart_flush(void) {
    volatile uint8_t *uart = (volatile uint8_t *)(uintptr_t)OSLAB_UART0_BASE;
    /* 线路状态第 6 位表示最后一个字节已经送完，单看第 5 位会提前返回。 */
    while ((uart[5] & 0x40) == 0)
        __asm__ volatile("nop");
}

/** @brief 关中断，等串口排空，再请求固件正常关机。即使固件意外返回也不再执行实验代码。 */
_Noreturn void kernel_shutdown(void) {
    /* 停止接收新的中断，防止刚刚排空串口又有中断处理函数输出。 */
    irq_off();
    oslab_uart_flush();
    (void)oslab_sbi_system_reset(0, 0);
    for (;;)
        __asm__ volatile("wfi");
}

/** @brief 打印不可恢复的错误并关机。
 * @param message 以零结尾的原因说明，打印结束前必须一直可读。
 */
_Noreturn void kernel_fail(const char *message) {
    /* 把原因放在关机前打印，kernel_shutdown 会等这行文字全部送完。 */
    oslab_printf("[C阶段参考] 内核错误：%s\n", message);
    kernel_shutdown();
}

/** @brief 只在 S 态观察三次时钟中断，结束时恢复原有的使能状态。 */
_Noreturn void oslab_main(void) {
    /* 先保存并关闭中断，装好陷阱入口和定时器后再打开，避免第一拍落到旧入口。 */
    uint64_t old_status, old_sie;
    __asm__ volatile("csrrci %0, sstatus, 2\ncsrr %1, sie"
                     : "=r"(old_status), "=r"(old_sie)::"memory");
    trap_install();
    oslab_printf("before: ticks=%u\n", clock_count());
    /* 10 MHz 下，一万拍是一毫秒。一秒后仍没数到三也要退出，留下读数。 */
    uint64_t start = ticks_now();
    if (oslab_sbi_time_set_timer(start + 10000).error)
        kernel_fail("TIME 设置失败");
    __asm__ volatile("csrw sie, %0\ncsrsi sstatus, 2" ::"r"(UINT64_C(32)) : "memory");
    while (clock_count() < 3 && ticks_now() - start < 10000000)
        __asm__ volatile("nop");
    irq_off();
    /* 撤掉期限，再恢复进来时的两个中断开关。 */
    if (oslab_sbi_time_set_timer(UINT64_MAX).error)
        kernel_fail("取消 TIME 失败");
    __asm__ volatile("csrw sie, %0" ::"r"(old_sie) : "memory");
    if (old_status & 2)
        __asm__ volatile("csrsi sstatus, 2" ::: "memory");
    oslab_printf("after: ticks=%u\n", clock_count());
    kernel_shutdown();
}
