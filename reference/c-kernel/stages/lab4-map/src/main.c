/** @file
 * @brief 仍在 S 态。换一次根表，在两个空间里读同一地址，再试一次跨页写。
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

/** @brief 验证一次地址空间操作的结果。失败时将表达式原文送到串口并关机。
 * @param expr 只求值一次，非零表示操作满足预期。
 */
#define REQUIRE(expr) do { if (!(expr)) kernel_fail(#expr); } while (0)

/** @brief 向相同的虚拟地址写入两个字母，验证每个空间只读到自己的值。
 * @param a 已在 0x20000 映射独立可写页的空间，用来写 A。
 * @param b 另一份有效空间，同一地址用来写 B。
 */
static void compare_spaces(void *a, void *b) {
    struct oslab_mapping first, second;
    REQUIRE(oslab_space_lookup(a, 0x20000, &first) == 0);
    REQUIRE(oslab_space_lookup(b, 0x20000, &second) == 0);
    /* 两份页表的映射要落在不同的物理页，接着用实际读写检查两者互不干扰。 */
    REQUIRE(first.physical != second.physical);
    uint8_t x = 'A', y = 'B', p = 0, q = 0;
    REQUIRE(oslab_space_copy_out(a, 0x20000, &x, 1) == 1);
    REQUIRE(oslab_space_copy_out(b, 0x20000, &y, 1) == 1);
    REQUIRE(oslab_space_copy_in(a, &p, 0x20000, 1) == 1);
    REQUIRE(oslab_space_copy_in(b, &q, 0x20000, 1) == 1);
    oslab_printf("A 读到 %c，B 读到 %c\n", p, q);
    REQUIRE(p == 'A' && q == 'B');
}

/** @brief 让四字节写入在第二页失败，回读第一页末尾，确认没有写入半个结果。
 * @param a 首页面尾已经放入 AB，后一页缺失或只读的地址空间。
 */
static void try_blocked_write(void *a) {
    uint8_t first[2];
    /* 从页尾前两字节开始，W、X 落在第一页，Y、Z 落在不可写的第二页。 */
    int64_t rc = oslab_space_copy_out(a, 0x20ffe, "WXYZ", 4);
    REQUIRE(rc == -14);
    REQUIRE(oslab_space_copy_in(a, first, 0x20ffe, 2) == 2);
    REQUIRE(first[0] == 'A' && first[1] == 'B');
    oslab_printf("跨页失败 %d，前两个字节仍是 %c%c\n", (int)rc, first[0], first[1]);
}

/** @brief 在同一个跨页位置依次试缺页、只读、可写三种情况。
 * @param a 0x20000 可写且 0x21000 尚未映射的空间，调用结束后两页都可写。
 */
static void cross_page(void *a) {
    REQUIRE(oslab_space_copy_out(a, 0x20ffe, "AB", 2) == 2);
    oslab_printf("第二页缺失\n");
    try_blocked_write(a);
    REQUIRE(oslab_space_map_zeroed_range(a, 0x21000, 1, 9) == 0);
    oslab_printf("第二页只读\n");
    try_blocked_write(a);
    uint64_t pa;

    /* 撤销后页归调用者。现在用可写权限把原页再交给 A。 */
    REQUIRE(oslab_space_unmap(a, 0x21000, &pa) == 0);
    REQUIRE(oslab_space_map(a, 0x21000, pa, 11) == 0);
    REQUIRE(oslab_space_copy_out(a, 0x20ffe, "WXYZ", 4) == 4);
    uint8_t bytes[4];
    REQUIRE(oslab_space_copy_in(a, bytes, 0x20ffe, 4) == 4);
    REQUIRE(memcmp(bytes, "WXYZ", 4) == 0);
    oslab_printf("补上可写页后读到 %c%c%c%c\n", bytes[0], bytes[1], bytes[2], bytes[3]);
}

/** @brief 建立两份地址空间，分别检查切换、相同虚拟地址的隔离和跨页复制。 */
_Noreturn void oslab_main(void) {
    /* 先运行物理页和坏指针的内核侧检查。后面的两个空间用于观察地址翻译与权限。 */
    trap_install();
    if (teaching_map_pool() != 0)
        kernel_fail("请在启动页表上、开中断之前映射页池");
    oslab_judge_lab_4_group_physical_pages_testcase();
    /* 只检查内核里的复制。还不需要 sret 或用户态 read。 */
    oslab_judge_lab_4_case_vm_bad_pointer_testcase();

    void *a = NULL, *b = NULL;
    REQUIRE(oslab_space_create(&a) == 0);
    REQUIRE(oslab_space_create(&b) == 0);

    /* 换到 A 之后，内核栈、代码和串口仍应可用。 */
    REQUIRE(oslab_space_activate(a) == 0);
    oslab_printf("已切到 A");
    REQUIRE(oslab_space_destroy(a) == -16);
    REQUIRE(oslab_space_activate(NULL) == 0);
    oslab_printf("，回到内核根\n");
    REQUIRE(oslab_space_map_zeroed_range(a, 0x20000, 1, 11) == 0);
    REQUIRE(oslab_space_map_zeroed_range(b, 0x20000, 1, 11) == 0);
    compare_spaces(a, b);
    cross_page(a);
    REQUIRE(oslab_space_destroy(b) == 0);
    REQUIRE(oslab_space_destroy(a) == 0);
    kernel_shutdown();
}
