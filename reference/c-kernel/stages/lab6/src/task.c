/** @file
 * @brief 内核和一个用户程序轮流使用处理器。把两处 oslab_task_switch 的参数排在一起看，一边保存的恰好是另一边要恢复的。
 */

#include "task.h"

/** @brief 每个任务保留 32 KiB 内核栈，容纳陷阱帧以及让出处理器时尚未返回的函数调用。 */
#define STACK_SIZE (32 * 1024)

/** @brief 内核换栈时由 task_switch.S 保存的调用现场。用户态寄存器另存在任务栈上的陷阱帧中。 */
struct context {
    uint64_t ra, /**< ret 跳转的内核地址。首次指向入口，以后指向上次切换的下一条指令。 */
        sp,      /**< 与 ra 配套的内核栈指针，恢复后仍能访问原来的局部变量。 */
        s[12];   /**< 按调用约定由被调函数保持的 s0 到 s11，每个寄存器占 8 字节。 */
};

/* task_switch.S 先存 ra 和 sp，再从偏移 16 起保存 s0 到 s11。 */
_Static_assert(offsetof(struct context, ra) == 0, "ra 的偏移须与汇编一致");
_Static_assert(offsetof(struct context, sp) == 8, "sp 的偏移须与汇编一致");
_Static_assert(offsetof(struct context, s) == 16, "s 的偏移须与汇编一致");
_Static_assert(sizeof(struct context) == 112, "内核现场须与汇编一致");

/** @brief 本阶段只有一个任务槽。创建时占用，退出只留下结果，等 join 收走后才空闲。 */
static struct {
    bool present,                           /**< 已成功创建且尚未回收，即使退出也暂时为真。 */
        current,                            /**< 处理器正在执行此程序或处理它的陷阱。 */
        exited;                             /**< 退出结果已经有效，不能再次运行。 */
    uint64_t id;                            /**< 本次占用分配的任务号，供 join 识别旧号码。 */
    int32_t status;                         /**< 退出状态，正常时为低八位退出码，异常时为 128 加异常码低八位。 */
    uint32_t reason;                        /**< 退出原因，1 表示 exit，2 表示用户同步异常。 */
    struct loaded_program program;          /**< 任务私有地址空间和第一次进入 U 态所需的参数。 */
    struct context context;                 /**< 调度到本槽时由汇编恢复的内核现场。 */
    _Alignas(16) uint8_t stack[STACK_SIZE]; /**< 内核栈向低地址增长，栈顶满足 16 字节对齐。 */
} task; /**< 唯一的任务记录。内核启动时各字段为零，表示空槽。 */

/** @brief 下次创建成功要发的任务号。只使用有符号 64 位数的正值范围，保留负数给错误码。 */
static uint64_t next_id = 1;
/** @brief run_once 调用者的保存区。任务让出或退出时靠它回到原栈。 */
static struct context caller;

/**
 * @brief 汇编先保存当前内核现场，再按另一份现场换栈。原现场再次被选中时此调用才返回。
 * @param old 可写的当前现场，调用期间不得移动。
 * @param next 要恢复的独立现场，须有有效的内核返回地址和栈指针。
 */
extern void oslab_task_switch(struct context *old, const struct context *next);

/**
 * @brief 首次用 sret 进入任务。汇编清理多余寄存器，之后发生陷阱才回到内核。
 * @param entry 写入 sepc 的用户入口地址。
 * @param sp 用户初始栈指针。a1 取 sp + 8，指向 argv 表。
 * @param kernel_sp 从用户态陷入时由 sscratch 取回的内核栈顶。
 * @param argc 放入 a0 的参数个数。这里固定为 0。
 */
extern _Noreturn void oslab_task_enter(uint64_t entry, uint64_t sp, uint64_t kernel_sp,
                                       uint64_t argc);

/**
 * @brief 为当前任务的系统调用借用地址空间。
 * @return 任务正在运行时返回其空间，否则返回 NULL。借用者不得销毁它。
 */
Space *task_current_space(void) {
    /* 交出处理器之后任务仍占槽，但此时已经切回启动页表。 */
    return task.current ? task.program.space : NULL;
}

/**
 * @brief 取得正在占用处理器的任务号。
 * @return 本次启动内唯一的正整数。控制权在内核调用者手中时返回 0。
 */
uint64_t task_current_id(void) {
    /* 即使任务还占着槽，yield 到下一次 run_once 之间也没有当前任务号。 */
    return task.current ? task.id : 0;
}

/** @brief 第一次切换用预设的 ra 进入这里，读取当前 sp 留作下次陷入时的栈顶。 */
static _Noreturn void enter(void) {
    uint64_t sp;
    /* 此处已在任务的内核栈上。用户栈指针另取自装载结果，两者不能混用。 */
    __asm__ volatile("mv %0,sp" : "=r"(sp));
    oslab_task_enter(task.program.entry, task.program.sp, sp, 0);
}

/**
 * @brief 创建一个无参数任务，退出后保留结果供 join 等待。
 * @param elf 调用期间可读的内核 ELF 缓冲区。
 * @param bytes 文件的实际字节数，不能超过 INT64_MAX。
 * @param out 接收任务号的独立可写位置。非空时失败写 0。
 * @return 成功返回 0。参数无效、槽满、编号耗尽或装载失败返回负错误码。
 */
int32_t oslab_task_create(const uint8_t *elf, uint64_t bytes, uint64_t *out) {
    if (!out)
        return -OSLAB_EINVAL;
    /* 先消除调用者可能留下的旧任务号。 */
    *out = 0;
    if (!elf || bytes > INT64_MAX)
        return -OSLAB_EINVAL;
    if (task.present)
        return -OSLAB_EAGAIN;
    if (next_id > INT64_MAX)
        return -OSLAB_EOVERFLOW;
    /* 先在局部变量里接收装载结果。失败时不占用任务槽，也不消耗任务号。 */
    struct loaded_program program;
    int rc = elf_load(elf, bytes, &program);
    if (rc)
        return rc;
    memset(&task, 0, sizeof task);
    task.present = true;
    task.id = next_id++;
    task.program = program;
    /* 第一次切入时没有上次调用可恢复，先构造出 ret 所需的入口地址和栈顶。 */
    task.context =
        (struct context){.ra = (uintptr_t)enter, .sp = (uintptr_t)task.stack + STACK_SIZE};
    *out = task.id;
    return 0;
}

/**
 * @brief 借用指定任务的地址空间。可在退出后、回收前查看，借用者不得销毁它。
 * @param id 创建成功时得到的任务号。
 * @param out 成功才写入空间句柄，任务一旦回收此句柄立即失效。
 * @return 成功返回 0，空输出指针返回 -OSLAB_EINVAL，未找到返回 -OSLAB_ENOENT。
 */
int32_t oslab_task_address_space(uint64_t id, void **out) {
    if (!out)
        return -OSLAB_EINVAL;
    if (!task.present || task.id != id)
        return -OSLAB_ENOENT;
    /* 核对过编号才能出借，避免旧任务号拿到新程序的空间。 */
    *out = task.program.space;
    return 0;
}

/**
 * @brief 让任务运行到一次 yield 或退出，恢复内核调用者的页表和栈。
 * @return 成功返回 0。没有任务、已经在运行或已经退出返回 -OSLAB_EBUSY。
 */
int32_t oslab_task_run_once(void) {
    if (!task.present || task.current || task.exited)
        return -OSLAB_EBUSY;
    /* 首次从 enter 开始，以后接在上次让出时的换栈处。 */
    task.current = true;
    oslab_space_activate(task.program.space);
    oslab_task_switch(&caller, &task.context);
    return 0;
}

/**
 * @brief 执行唯一的任务到结束，退出后仍需 join 回收。
 * @return 正常取得终态返回 0。槽为空、正在运行或已退出返回 -OSLAB_EBUSY。
 */
int32_t oslab_task_run(void) {
    if (!task.present || task.current || task.exited)
        return -OSLAB_EBUSY;
    /* yield 只结束一轮，重新进入 run_once 才能继续执行原来的任务。 */
    while (!task.exited) {
        int rc = oslab_task_run_once();
        if (rc)
            return rc;
    }
    return 0;
}

/** @brief 先切回启动页表，再把 CPU 交给 run_once 的调用者。任务下次被选中时才从这里返回。 */
static void return_to_caller(void) {
    /* 两个内核栈都映射在高半区。换回启动页表后仍可安全访问当前栈。 */
    task.current = false;
    oslab_space_activate(NULL);
    oslab_task_switch(&task.context, &caller);
}

/** @brief 把处理器交回内核调用者。再次运行此任务时，从这里继续返回。 */
void task_yield_current(void) {
    /* 保留任务的内核现场，不写退出结果，下一轮仍可从这次调用后继续。 */
    return_to_caller();
}

/**
 * @brief 保存退出结果并永久交出处理器。换回调用者的栈后才能回收本任务。
 * @param status 正常退出码，或 128 加同步异常码的低八位。
 * @param reason 正常退出为 1，用户异常为 2，供 join 区分状态的来源。
 */
_Noreturn void task_exit_current(int32_t status, uint32_t reason) {
    /* 先把结果放在槽内。交出处理器后，内核只能通过这个槽取回它。 */
    task.status = status;
    task.reason = reason;
    task.exited = true;
    return_to_caller();
    kernel_fail("退出的任务再次进入");
}

/**
 * @brief 等待并回收指定任务。即使尚未运行，join 也会启动程序。
 * @param task_id 创建任务时返回的非零编号。
 * @param out_status 成功时写入退出码或 128 加异常码低八位。
 * @param out_reason 成功时写入 1 表示正常退出，2 表示用户异常。两个输出须独立可写。
 * @return 成功返回 0，参数、任务号或运行状态有误返回负错误码，保留两个输出。
 */
int32_t oslab_task_join(uint64_t task_id, int32_t *out_status, uint32_t *out_reason) {
    if (!out_status || !out_reason)
        return -OSLAB_EINVAL;
    if (!task.present || task.id != task_id)
        return -OSLAB_ENOENT;
    /* 只有尚无终态时才需要运行，已经退出的任务可以直接回收。 */
    if (!task.exited) {
        int rc = oslab_task_run();
        if (rc)
            return rc;
    }
    /* 现在已回到调用者的页表和栈。先归还用户页，确保回收成功才交付结果。 */
    task.program.space->task_owned = false;
    int rc = space_destroy(task.program.space);
    if (rc)
        return rc;
    *out_status = task.status;
    *out_reason = task.reason;
    memset(&task, 0, sizeof task);
    return 0;
}
