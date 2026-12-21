/** @file
 * @brief 在用户程序两次读同一字节之间，回到内核运行一段代码。
 */

#include "kernel.h"
#include <pages-c.h>
#include <kernel-c.h>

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

/** @brief 先试用户堆增减，再跟踪一个任务怎样从 yield 之后继续执行直至退出。 */
_Noreturn void oslab_main(void) {
    /* 把堆和暂停分开试。若前一项正常而后一项卡住，先看恢复后的指令地址。 */
    trap_install();
    if (teaching_map_pool() != 0)
        kernel_fail("请在启动页表上、开中断之前映射页池");
    if (teaching_run("heap"))
        kernel_fail("伸缩用户堆失败");
    uint64_t id = 0;
    /* 这次自己分开执行 create、run_once 和 join，观察中间停下的地方。 */
    if (teaching_create("teaching/pause.elf", 0, NULL, &id))
        kernel_fail("创建暂停示例失败");
    if (oslab_task_run_once())
        kernel_fail("运行第一个回合失败");
    oslab_printf("[内核] 第一次 run_once 已返回\n");
    int32_t status = -1;
    uint32_t reason = 0;
    int32_t rc = oslab_task_join(id, &status, &reason);
    oslab_printf("[内核] join=%d reason=%u status=%d\n", rc, reason, status);
    if (rc || reason != 1 || status)
        kernel_fail("任务没有从 yield 之后正常运行到退出");
    oslab_judge_lab_6_testcase();
    kernel_shutdown();
}
