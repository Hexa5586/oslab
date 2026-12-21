/** @file
 * @brief 先在内核里找到 cat 的前四个字节，再试 26 次换根。
 */

#include "kernel.h"
#include <pages-c.h>

/** @brief 内存盘有效内容的首地址和尾后地址。二者之差不包括整块预留区的余量。 */
extern uint8_t __ramdisk_start[], __ramdisk_used_end[];

/** @brief 按链接脚本记录的有效字节数挂载本次启动的课程内存盘。
 * @return 成功为 0。边界颠倒或镜像格式非法返回 -22。
 */
static int32_t mount_course(void) {
    uintptr_t start = (uintptr_t)__ramdisk_start;
    uintptr_t end = (uintptr_t)__ramdisk_used_end;
    /* 先比较再做无符号减法，避免颠倒的边界变成巨大长度。 */
    if (end < start) return -22;
    return oslab_minifs_mount(__ramdisk_start, end - start);
}

/** @brief 用文件名的三个字节查目录，打印返回值和文件长度，若足够长再读四字节 ELF 标识。 */
static void show_cat(void) {
    const uint8_t *p = NULL;
    uint64_t n = 0;
    int32_t rc = oslab_minifs_lookup((const uint8_t *)"cat", 3,
                                      &p, &n);
    oslab_printf("cat lookup=%d bytes=%u\n", rc, (unsigned)n);
    /* 只有查找成功、地址有效且长度足够，才能在卸载前借读四个字节。 */
    if (rc == 0 && p && n >= 4)
        oslab_printf("%x %x %x %x\n", (unsigned)p[0],
                     (unsigned)p[1], (unsigned)p[2], (unsigned)p[3]);
}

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

/** @brief 借用课程内存盘，查出 cat 的前四个字节，再单独测试挂载和换根。 */
_Noreturn void oslab_main(void) {
    /* 这一步只从内核查目录。查到的指针借自镜像，必须在卸载前读完。 */
    trap_install();
    if (teaching_map_pool() != 0)
        kernel_fail("请在启动页表上、开中断之前映射页池");
    /* 维持这一阶段沿用的时钟设置，挂载本身不启动用户任务。 */
    timer_start();
    int32_t rc = mount_course();
    oslab_printf("mount=%d\n", rc);
    if (rc == 0) {
        show_cat();
        rc = oslab_minifs_unmount();
        oslab_printf("unmount=%d\n", rc);
    }
    if (rc != 0)
        kernel_fail("检查挂载或卸载的返回值");
    oslab_judge_lab_9_group_mount_testcase();
    kernel_shutdown();
}
