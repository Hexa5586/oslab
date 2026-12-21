/** @file
 * @brief 先让一个无参数程序跑到结束。程序退出时留下结果，等 join 来取走并回收。
 */

#include "task.h"

/** @brief 本阶段只有一个任务槽。创建时占用，退出只留下结果，等 join 收走后才空闲。 */
static struct {
    bool present,                    /**< 已成功创建且尚未回收，即使退出也暂时为真。 */
        running,                     /**< 处理器正在执行此程序或处理它的陷阱。 */
        exited;                      /**< 退出结果已经有效，不能再次运行。 */
    uint64_t id;                     /**< 本次占用分配的任务号，供 join 识别旧号码。 */
    struct loaded_program program;   /**< 任务私有地址空间和第一次进入 U 态所需的参数。 */
    struct oslab_user_result result; /**< 执行结束后留给 join 的状态和原因。 */
} task; /**< 唯一的任务记录。内核启动时各字段为零，表示空槽。 */

/** @brief 下次创建成功要发的任务号。只使用有符号 64 位数的正值范围，保留负数给错误码。 */
static uint64_t next_id = 1;

/**
 * @brief 为当前任务的系统调用借用地址空间。
 * @return 任务正在运行时返回其空间，否则返回 NULL。借用者不得销毁它。
 */
Space *task_current_space(void) {
    /* 只有同步执行期间，write 才能用这个地址空间解释用户指针。 */
    return task.running ? task.program.space : NULL;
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
    task.present = true;
    task.running = task.exited = false;
    task.id = next_id++;
    task.program = program;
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
 * @brief 执行唯一的任务到结束，退出后仍需 join 回收。
 * @return 正常取得终态返回 0。槽为空、正在运行或已退出返回 -OSLAB_EBUSY，进入用户态失败则传回相应错误。
 */
int32_t oslab_task_run(void) {
    if (!task.present || task.running || task.exited)
        return -OSLAB_EBUSY;
    /* 进入用户态之前先标记正在运行，write 才能根据这个标志借到用户页表。 */
    task.running = true;
    int rc = user_execute_task_root(task.program.space->root, task.program.entry,
                                    task.program.sp, &task.result);
    /* 汇编已返回原栈。只有真正执行过用户程序，result 才有可交给 join 的值。 */
    task.running = false;
    if (!rc)
        task.exited = true;
    return rc;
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
    *out_status = (int32_t)task.result.status;
    *out_reason = (uint32_t)task.result.reason;
    memset(&task, 0, sizeof task);
    return 0;
}

/**
 * @brief 检查完整源区间后分批向串口发送，避免后一页不可读却已经发出前一页。
 * @param fd 标准输出 1 或标准错误 2。
 * @param address 源缓冲区的用户虚拟地址。
 * @param count 要发送的字节数，0 表示不发送。
 * @return 成功返回字节数，描述符或地址无效返回负错误码。
 */
static int64_t write_output(uint64_t fd, uint64_t address, size_t count) {
    if (fd != 1 && fd != 2)
        return -OSLAB_EBADF;
    Space *space = task_current_space();
    int rc = user_validate(space, address, count, false);
    if (rc)
        return rc;
    /* 用固定小数组中转，用户请求再长也不扩大内核栈占用。 */
    uint8_t bytes[128];
    for (size_t done = 0; done < count;) {
        size_t n = count - done;
        if (n > sizeof(bytes))
            n = sizeof(bytes);
        if (user_copy_in(space, bytes, address + done, n))
            kernel_fail("已验证的输出映射变化");
        uart_write(bytes, n);
        done += n;
    }
    return (int64_t)count;
}

/**
 * @brief 从同步执行的 ELF 程序接收非 exit 调用。
 * @param frame a7 保存调用号，a0 到 a2 分别给出文件描述符、用户地址和字节数。
 * @return write 返回实际字节数或负错误码，其他调用返回 -OSLAB_ENOSYS。
 */
int64_t user_syscall(struct trap_frame *frame) {
    /* a7 选择调用。exit 已在用户态返回路径中处理，这里只认 write。 */
    if (frame->x[17] == OSLAB_SYS_WRITE)
        return write_output(frame->x[10], frame->x[11], frame->x[12]);
    return -OSLAB_ENOSYS;
}
