/** @file
 * @brief 传入 7 和 9，分别看看外部函数调用了几次我们的回调。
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

/** @brief 调用另一个编译单元里的加法。
 * @param value 原始输入，本例用 7 和 9。
 * @return value 加 5。
 */
extern uint64_t oslab_linking_external_add(uint64_t value);

/** @brief 让库函数反过来调用内核提供的函数。
 * @param value 传给库的原始值。
 * @param callback 接收 value 加 1 的函数，必须可调用并返回一个 64 位无符号数。
 * @return 回调的返回值再加 2。
 */
extern uint64_t oslab_linking_external_callback(uint64_t value, uint64_t (*callback)(uint64_t));

/** @brief 本次输入实际触发的回调次数。每次调用外部函数前清零。 */
static unsigned calls;

/** @brief 记下一次回调并计算乘积。
 * @param x 外部函数已经加过 1 的值。
 * @return x 的三倍，外部函数还会对这个结果加 2。
 */
static uint64_t triple(uint64_t x) {
    /* 库只负责加一和最后加二。在乘三的这一步计数，才能发现库重复调用回调。 */
    ++calls;
    return x * 3;
}

/** @brief 让同一输入走直接调用和回调两条路，同时核对返回值与调用次数。
 * @param x 传给两条路径的原始整数。本例选小数值便于心算。
 */
static void try_input(uint64_t x) {
    /* 每个输入单独计数，即使两次回调返回相同的值也能发现多调用。 */
    calls = 0;
    uint64_t direct = oslab_linking_external_add(x);
    uint64_t back = oslab_linking_external_callback(x, triple);
    oslab_printf("x=%u direct=%u callback=%u calls=%u\n", (unsigned)x, (unsigned)direct,
                 (unsigned)back, calls);
    if (direct != x + 5 || back != (x + 1) * 3 + 2 || calls != 1)
        kernel_fail("检查回调的参数和次数");
}

/** @brief 分别试用外部函数、回调、固件时钟和内核堆，再进入本组测试。 */
_Noreturn void oslab_main(void) {
    /* 连续试两个输入可以发现回调写死了结果，或把上次的次数也算了进来。 */
    try_input(7);
    try_input(9);

    /* 先确认 TIME 可用。约好一秒后的中断，随即把期限移到最大值。 */
    OslabSbiRet time = oslab_sbi_base_probe_extension(0x54494d45);
    if (time.error || !time.value)
        kernel_fail("没有可用的 TIME 扩展");
    uint64_t now;
    __asm__ volatile("rdtime %0" : "=r"(now));
    if (oslab_sbi_time_set_timer(now + 10000000).error ||
        oslab_sbi_time_set_timer(UINT64_MAX).error)
        kernel_fail("设置 TIME 失败");

    /* 试写刚分到的最后一个字节。归还后只用读回的数。 */
    volatile uint8_t *bytes = oslab_heap_alloc(32, 16);
    if (!bytes)
        kernel_fail("分配失败");
    bytes[31] = 90;
    unsigned last = bytes[31];
    oslab_heap_free((void *)bytes);
    oslab_printf("TIME available, bytes[31]=%u\n", last);
    if (last != 90)
        kernel_fail("堆对象读回错误");
    oslab_judge_lab_2_testcase();
    kernel_shutdown();
}
