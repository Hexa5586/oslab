/** @file
 * @brief 一次陷阱可能来自正在运行的任务，也可能来自内核单独执行的用户程序。先看谁正在用这张栈。
 */

#include "services.h"

/** @brief trap.S 提供的硬件入口。按寄存器编号保存现场，调用分派函数，再按帧中指定的位置 sret。 */
extern void oslab_trap_entry(void);

/**
 * @brief 分派用户程序和内核的陷阱。时钟可能打断任意指令，只有用户 ecall 要跳过四字节。
 * @param frame 汇编保存在内核栈上的现场。处理后汇编从同一份帧中取得返回位置与寄存器。
 */
void oslab_trap_dispatch(struct trap_frame *frame);

/**
 * @brief 在汇编恢复寄存器前处理延后的抢占请求。
 * @param frame 即将交给 sret 的帧，可能已改为内核返回现场。
 */
void oslab_pre_user_return(struct trap_frame *frame);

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
 * @brief 按 a7 分派任务的 ecall，只有 exit 永久离开用户程序。
 * @param frame 从 a0 开始取参数。返回前将结果或负错误码写回帧的 a0，并越过 ecall。
 */
static void syscall(struct trap_frame *frame) {
    uint64_t number = frame->x[17];
    int64_t result;
    /* ecall 占 4 字节。即使调用号未知，也要跳到它后面。 */
    frame->sepc += 4;
    switch (number) {
    case OSLAB_SYS_EXIT:
        /* 任务接口只取退出状态的低八位。后面的 1 表示主动退出。 */
        task_exit_current((uint8_t)frame->x[10], 1);
    case OSLAB_SYS_BRK:
        /* brk 直接返回堆顶地址。用当前任务自己的空间解释 a0。 */
        result = (int64_t)oslab_space_brk(task_current_space(), frame->x[10]);
        break;
    case OSLAB_SYS_SLEEP:
        result = task_sleep(frame);
        break;
    case OSLAB_SYS_YIELD:
        result = 0;
        break;
    case OSLAB_SYS_READ:
        result = read_input(frame->x[10], frame->x[11], frame->x[12]);
        break;
    case OSLAB_SYS_WRITE:
        result = write_output(frame->x[10], frame->x[11], frame->x[12]);
        break;
    /* 同一类调用把整帧交给相应模块，仍由 a7 区分具体操作。 */
    case OSLAB_SYS_MQ_CREATE:
    case OSLAB_SYS_MQ_SEND:
    case OSLAB_SYS_MQ_RECV:
    case OSLAB_SYS_MQ_DESTROY:
        result = mq_syscall(frame);
        break;
    case OSLAB_SYS_FILE_CREATE:
    case OSLAB_SYS_FILE_DELETE:
    case OSLAB_SYS_FILE_READ:
    case OSLAB_SYS_FILE_WRITE:
    case OSLAB_SYS_FILE_NEXT:
    case OSLAB_SYS_FILE_STAT:
    case OSLAB_SYS_FILE_RENAME:
        result = minifs_syscall(frame);
        break;
    case OSLAB_SYS_SPAWN:
        result = spawn(frame);
        break;
    case OSLAB_SYS_DISPLAY_SUBMIT:
    case OSLAB_SYS_INPUT_READ:
        result = graphics_syscall(frame);
        break;
    default:
        result = -OSLAB_ENOSYS;
        break;
    }

    /* 换栈之前把返回值写入原来的帧。任务再被选中，汇编就从这里恢复 a0。 */
    frame->x[10] = (uint64_t)result;
    /* 按键读取也让出一次，避免连续轮询的程序独占处理器。 */
    if (number == OSLAB_SYS_YIELD || number == OSLAB_SYS_INPUT_READ)
        task_yield_current();
}

/**
 * @brief 分派用户程序和内核的陷阱。时钟可能打断任意指令，只有用户 ecall 要跳过四字节。
 * @param frame 汇编保存在内核栈上的现场。处理后汇编从同一份帧中取得返回位置与寄存器。
 */
void oslab_trap_dispatch(struct trap_frame *frame) {
    /* 先让 user_entry.c 检查这是不是由 oslab_space_execute 进入的程序。 */
    if (user_handle_trap(frame))
        return;
    /* 最高位为 1 表示中断，低位的 5 表示 S 态时钟。允许打断用户任务，也允许在调度器空闲时到来。 */
    if (frame->scause == ((UINT64_C(1) << 63) | 5))
        task_timer();
    else if (frame->scause == 8 && !(frame->sstatus & 0x100))
        syscall(frame);
    else {
        trap_report(frame);
        /* 只有当前任务自己的同步异常能按任务退出处理。其余情况缺少安全的恢复点。 */
        if (!(frame->sstatus & 0x100) && !(frame->scause >> 63) && task_current_id())
            task_exit_current(128 + (int32_t)(frame->scause & 255), 2);
        kernel_fail("无法处理这次陷阱");
    }
}

/**
 * @brief 在汇编恢复寄存器前处理延后的抢占请求。
 * @param frame 即将交给 sret 的帧，可能已改为内核返回现场。
 */
void oslab_pre_user_return(struct trap_frame *frame) {
    /* 进入 U 态以前才检查是否用完了时间片。单独执行的小程序不参与轮转。 */
    if (!user_running())
        task_before_user_return(frame);
}
