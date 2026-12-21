/** @file
 * @brief 从 trap.S 进来时，寄存器已经存在栈上。改写帧里的 a0 和 sepc，用户程序就能拿到结果、接着走。
 */

#include "kernel.h"

/** @brief trap.S 提供的硬件入口。按寄存器编号保存现场，调用分派函数，再按帧中指定的位置 sret。 */
extern void oslab_trap_entry(void);

/**
 * @brief 先处理同步执行的用户程序。其余陷阱只接受时钟中断，其他情况报告后停机。
 * @param frame 汇编保存在内核栈上的现场。处理后汇编从同一份帧中取得返回位置与寄存器。
 */
void oslab_trap_dispatch(struct trap_frame *frame);

/**
 * @brief 按十六进制输出完整的 RV64 寄存器值。oslab_printf 的 %x 只能接收 unsigned int。
 * @param value 待打印的 64 位值。固定输出 16 位，保留前导零。
 */
static void print_csr(uint64_t value) {
    char text[16];
    /* 每次取最低四位填在右侧，最后按长度发送，数组无需为结尾的零留位置。 */
    for (unsigned i = 0; i < sizeof text; i++) {
        text[15 - i] = "0123456789abcdef"[value & 15];
        value >>= 4;
    }
    uart_write(text, sizeof text);
}

/**
 * @brief 按原始陷阱帧输出特权级、原因、指令地址和附加信息，保留现场供后续处理。
 * @param frame 尚未改作返回现场的只读陷阱帧。
 */
void trap_report(const struct trap_frame *frame) {
    /* 当前一定在 S 态处理陷阱。被打断的特权级要从帧中的 SPP 读取。 */
    oslab_printf("[%s 态陷阱] scause=0x", frame->sstatus & 0x100 ? "S" : "U");
    print_csr(frame->scause);
    oslab_printf(" sepc=0x");
    print_csr(frame->sepc);
    oslab_printf(" stval=0x");
    print_csr(frame->stval);
    oslab_uart_put('\n');
}

/** @brief 把汇编入口写入 stvec，并清空 sscratch 表示当前使用内核栈。进入 U 态前才写入栈顶。 */
void trap_install(void) {
    /* 从内核陷入时，入口用零值识别已经可用的内核栈，无须改用用户提供的 sp。 */
    __asm__ volatile("csrw stvec,%0\ncsrw sscratch,zero" ::"r"(oslab_trap_entry) : "memory");
}

/**
 * @brief 先处理同步执行的用户程序。其余陷阱只接受时钟中断，其他情况报告后停机。
 * @param frame 汇编保存在内核栈上的现场。处理后汇编从同一份帧中取得返回位置与寄存器。
 */
void oslab_trap_dispatch(struct trap_frame *frame) {
    /* 先让 user_entry.c 检查这是不是由 oslab_space_execute 进入的程序。 */
    if (user_handle_trap(frame))
        return;
    /* 最高位为 1 表示中断，低位的 5 表示 S 态时钟。这里先取消它，保留原 sepc。 */
    if (frame->scause == ((UINT64_C(1) << 63) | 5)) {
        if (oslab_sbi_time_set_timer(UINT64_MAX).error)
            kernel_fail("清除时钟中断失败");
        return;
    }
    trap_report(frame);
    kernel_fail("无法处理这次陷阱");
}
