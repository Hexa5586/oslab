/** @file
 * @brief 从启动代码接过控制权，在同一次开机里跑完各组用例，再启动 shell。
 */

#include "kernel.h"
#include <pages-c.h>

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
    /* shell 等串口输入时，也收一下图形窗口里的按键。 */
    graphics_poll();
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
    oslab_printf("[C参考内核] 内核错误：%s\n", message);
    kernel_shutdown();
}

/** @brief 完整参考从这里接手启动汇编准备好的栈、页表和堆，测试完成后进入交互，直到 shell 退出。 */
_Noreturn void oslab_main(void) {
    /* 测试与交互使用同一个内核。入口顺序决定实际执行什么，评测菜单只决定报告哪些结果。 */
    trap_install();
    if (teaching_map_pool() != 0)
        kernel_fail("请在启动页表上、开中断之前映射页池");
    if (devices_init() != 0)
        kernel_fail("设备窗口准备失败");
    /* 设备寄存器已用静态表映好。到这里还没有占用普通页。 */
    oslab_judge_lab_1_testcase();
    oslab_judge_lab_2_testcase();
    oslab_judge_lab_3_testcase();
    /* 下面的任务可以因时钟中断暂时离开处理器。 */
    timer_start();
    oslab_judge_lab_4_testcase();
    oslab_judge_lab_5_testcase();
    oslab_judge_lab_6_testcase();
    oslab_judge_lab_7_testcase();
    oslab_judge_lab_8_testcase();
    oslab_judge_lab_9_testcase();
    oslab_judge_lab_10_testcase();
    oslab_judge_lab_11_testcase();
    /* 单独调用文件扩展组。实验九的基础入口只检查挂载和整文件操作。 */
    oslab_judge_lab_9_group_extensions_testcase();
    /*
     * 键盘队列要占普通页。等页池容量和资源回收都检查过后，再初始化键盘。
     */
    if (input_init() != 0)
        kernel_fail("键盘初始化失败");
    oslab_printf("[C参考内核] 开始图形选做公开测试。\n");
    oslab_judge_lab_12_testcase();

    /* 图形用例已经关闭显示服务，交互用的 shell 还要再启动一次。 */
    if (oslab_display_start() != 0)
        kernel_fail("显示服务初始化失败");
    oslab_printf("OSLAB_REFERENCE_KERNEL_READY\n");
    services_run_shell();
}
