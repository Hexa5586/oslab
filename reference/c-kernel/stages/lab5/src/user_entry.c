/** @file
 * @brief 在指定的根页表上执行一段用户程序。用户代码退出或出错时，让最后一次 sret 回到内核的返回指令。
 */

#include "task.h"

/** @brief 内核调用者的原始现场，raw_user.S 在进入用户态之前保存。与用户陷阱帧分开存放。 */
struct return_state {
    uint64_t x[32], /**< 按编号保存通用寄存器。恢复 x1 和 x2 就有了原来的返回地址和栈。 */
        sstatus,    /**< 关中断前的特权状态，返回时用它还原原有中断开关。 */
        satp;       /**< 调用前生效的地址翻译配置，退出用户程序时恢复。 */
};

/* raw_user.S 先保存 32 个通用寄存器，再写 sstatus 和 satp。 */
_Static_assert(offsetof(struct return_state, sstatus) == 256, "sstatus 的偏移须与汇编一致");
_Static_assert(offsetof(struct return_state, satp) == 264, "satp 的偏移须与汇编一致");
_Static_assert(sizeof(struct return_state) == 272, "返回现场须与汇编一致");

/** @brief 一次同步执行独占的内核存储。用户程序运行期间，调用者的原栈保持不动。 */
static struct {
    bool active;                       /**< 从占用现场一直到写好结果为真，也用于拒绝重入。 */
    bool task_mode;                    /**< 区分无参数 ELF 任务与内核直接执行的短程序。 */
    uint64_t terminal_cause;           /**< 同步异常时保存原始 scause，任务模式用它换算退出状态。 */
    struct return_state saved;         /**< 原调用现场。进入 U 态后只读，到本次返回为止。 */
    _Alignas(16) uint8_t stack[16384]; /**< 独立的 16 KiB 陷阱栈，栈顶按 16 字节对齐。 */
} execution; /**< 全机共用这一份保存区，同一时刻只容纳一次同步调用。 */

/**
 * @brief 保存内核现场，切换页表和栈，用第一次 sret 进入 U 态。
 * @param satp 含 Sv39 模式号与物理根页号的新寄存器值。
 * @param entry 作为 sepc 的用户入口虚拟地址。
 * @param sp 作为 x2 的初始用户栈指针。
 * @param kernel_sp 存入 sscratch 的内核栈顶，供 trap.S 换栈。
 * @param context 可写的调用者现场，返回前不得覆盖。
 * @param argv 无参数 ELF 传 sp + 8，短程序传 0，汇编把它放入 a1。
 * @return 返回 finish 留在 a0 的非负退出状态或负错误码。
 */
extern int64_t oslab_raw_user_run(uint64_t satp, uint64_t entry, uint64_t sp,
                                  uint64_t kernel_sp, struct return_state *context,
                                  uint64_t argv);

/** @brief 最后一次 sret 的目标。此时已恢复调用者的 ra、sp 和页表，ret 直接返回原调用点。 */
extern void oslab_raw_user_resume(void);

/**
 * @brief 在指定的根页表上同步运行用户代码。返回前恢复调用者的页表和寄存器。
 * @param root 页对齐的物理根表地址，须保留内核代码、栈和静态区映射。
 * @param entry 用户区内的起始虚拟地址，按 2 字节对齐。
 * @param sp 初始用户栈指针，16 字节对齐，可等于 USER_HIGH。
 * @param out 可写的结束结果。仅进入过用户态才写入，正常退出的原因为 1，出错为 2。
 * @return 完成执行返回 0，包括用户异常。参数错误返回 -OSLAB_EINVAL，重入返回 -OSLAB_EBUSY。
 */
int user_execute_root(uint64_t root, uint64_t entry, uint64_t sp,
                      struct oslab_user_result *out) {
    /* 先核对地址范围和对齐。入口是否真的可执行由首次取指检验，取指异常也会留下结果。 */
    if (!out || (root & 4095) || root < 0x80200000 || root >= 0x90000000 || entry < USER_LOW ||
        entry >= USER_HIGH || (entry & 1) || sp < USER_LOW || sp > USER_HIGH || (sp & 15))
        return -OSLAB_EINVAL;
    if (execution.active)
        return -OSLAB_EBUSY;

    /* 只有一份 saved 和一张陷阱栈，须等本次调用返回以后才能再借。 */
    execution.active = true;
    execution.terminal_cause = 0;
    /* 模式号 8 放在最高四位。根表按 4 KiB 对齐，右移 12 位换成物理页号。 */
    uint64_t satp = (UINT64_C(8) << 60) | (root >> 12);
    uintptr_t top = (uintptr_t)execution.stack + sizeof execution.stack;
    /* 无参任务的 argc 为 0。紧跟在它后面的是 argv 表的空指针。 */
    uint64_t argv = execution.task_mode ? sp + 8 : 0;
    int64_t status = oslab_raw_user_run(satp, entry, sp, top, &execution.saved, argv);
    /* 已回到原页表。汇编的返回值描述程序结果，本函数返回的 0 表示这次执行已经完成。 */
    *out = (struct oslab_user_result){status, status >= 0 ? 1 : 2};
    /* 至此才可让下一次调用复用保存区和陷阱栈。 */
    execution.active = false;
    return 0;
}

/**
 * @brief 借用已有空间同步执行用户程序，返回时空间仍归调用者。
 * @param space 非空的有效内核空间句柄，调用期间不得销毁。
 * @param entry 按 2 字节对齐的用户入口虚拟地址。
 * @param sp 按 16 字节对齐的用户栈指针，允许取用户区上界。
 * @param out 接收程序状态和结束原因。未进入 U 态时保持原值。
 * @return 执行完成返回 0，参数错误或保存区忙返回负错误码。
 */
int32_t oslab_space_execute(void *space, uint64_t entry, uint64_t sp,
                            struct oslab_user_result *out) {
    if (!space)
        return -OSLAB_EINVAL;
    /* 外部句柄指向内核维护的 Space。取出根表物理地址后，实际切换由汇编完成。 */
    return user_execute_root(((Space *)space)->root, entry, sp, out);
}

/**
 * @brief 把即将恢复的帧改成内核调用者的现场。
 * @param frame 本次调用的用户陷阱帧，trap.S 即将从中恢复寄存器。
 * @param result 代替原 a0 的结果，汇编 ret 后由 oslab_raw_user_run 的调用者接收。
 */
static void finish(struct trap_frame *frame, int64_t result) {
    /* 恢复原页表后仍能访问内核静态区和陷阱栈。先恢复全套寄存器，再单独覆盖返回值。 */
    space_activate_satp(execution.saved.satp);
    for (unsigned i = 0; i < 32; i++)
        frame->x[i] = execution.saved.x[i];
    frame->x[10] = (uint64_t)result;
    /* SPP 置 1，返回 S 态。把原来的 SIE 放进 SPIE，等 sret 恢复。 */
    frame->sstatus = (execution.saved.sstatus & ~UINT64_C(0x122)) | 0x100 |
                     ((execution.saved.sstatus & 2) << 4);
    /* 令 sret 先跳到汇编中的 ret，随后由恢复的 ra 指回原函数。回到内核后 sscratch 应为零。 */
    frame->sepc = (uintptr_t)oslab_raw_user_resume;
    frame->kernel_sp = 0;
}

/**
 * @brief 只接手当前同步调用从 U 态带回的陷阱。
 * @param frame 汇编保存的现场，可改写为继续执行的用户帧或返回调用者的内核帧。
 * @return 已处理为真。来源不符或不识别的中断返回假，留给分派函数。
 */
bool user_handle_trap(struct trap_frame *frame) {
    if (!execution.active || (frame->sstatus & 0x100))
        return false;
    /* 原因码 8 对应 U 态 ecall。a7 选择调用，a0 在 exit 时给出状态。 */
    if (frame->scause == 8) {
        if (frame->x[17] == OSLAB_SYS_EXIT) {
            uint64_t code = frame->x[10];
            /* 只有任务取低八位。实验三直接调用 exit(4660) 时要保留整个数。 */
            if (execution.task_mode)
                code = (uint8_t)code;
            finish(frame, code <= INT32_MAX ? (int64_t)code : -OSLAB_EINVAL);
        } else {
            int64_t result = execution.task_mode ? user_syscall(frame) : -OSLAB_ENOSYS;
            frame->x[10] = (uint64_t)result;
            /* ecall 占 4 字节，返回时要跳过它。 */
            frame->sepc += 4;
        }
    } else if (frame->scause == ((UINT64_C(1) << 63) | 5)) {
        /* 时钟中断可以打断任意指令。处理完仍从原来的 sepc 继续。 */
        if (oslab_sbi_time_set_timer(UINT64_MAX).error)
            kernel_fail("取消用户程序的时钟失败");
    } else if (!(frame->scause >> 63)) {
        /* 同步异常若照原 sepc 返回，可能立刻重复触发。先记录原始现场，再终止这次执行。 */
        execution.terminal_cause = frame->scause;
        trap_report(frame);
        finish(frame, -OSLAB_EFAULT);
    } else {
        return false;
    }
    return true;
}

/**
 * @brief 借用同步入口执行无参数 ELF，按任务约定整理退出状态。
 * @param root 任务私有根页表的物理地址，运行期间保持有效。
 * @param entry 已装载的用户入口虚拟地址。
 * @param sp 指向 argc 的用户栈地址，sp + 8 处是空的 argv 表。
 * @param out 成功时写入低八位退出码或 128 加异常码低八位，并写入原因。
 * @return 执行完成返回 0。保存区占用或参数错误时返回负错误码，保留原结果。
 */
int user_execute_task_root(uint64_t root, uint64_t entry, uint64_t sp,
                           struct oslab_user_result *out) {
    if (execution.active)
        return -OSLAB_EBUSY;
    /* 标志只在同步执行期间有效，返回前还原它，下一次短程序仍按原约定运行。 */
    execution.task_mode = true;
    int rc = user_execute_root(root, entry, sp, out);
    execution.task_mode = false;
    /* 任务接口要把异常原因折算为状态值，不能把同步入口的负错误码直接留给 join。 */
    if (!rc && out->reason == 2)
        out->status = (int64_t)(128 + (execution.terminal_cause & 255));
    return rc;
}
