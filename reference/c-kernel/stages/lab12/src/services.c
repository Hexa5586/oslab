/** @file
 * @brief 前台输入从 shell 交给它启动的程序。子任务退出或通知撤销后，再还给 shell。
 */
#include "services.h"
#include <kernel-c.h>
#include "argv_stack.h"

/** @brief 当前获准读取串口的任务号。开机时为 0，表示暂时没有前台读者。 */
static uint64_t stdin_owner;
/** @brief 标准输入归属的代次，每次真正易主才递增一次。阻塞的读者据此判断旧请求是否失效。 */
static uint64_t stdin_generation;
static int32_t input_byte = -1; /**< 时钟轮询和 read 共用的一个暂存字节。-1 表示空，0 到 255 都是有效输入。 */

/**
 * @brief 改变输入归属并唤醒旧读者，让它有机会结束原来的 read。未换人时保持原状。
 * @param id 已核实的新前台任务号，传 0 清空归属。
 */
static void change_stdin_owner(uint64_t id) {
    uint64_t previous = stdin_owner;
    if (previous == id)
        return;
    stdin_owner = id;
    /* 归属从 A 转给 B 再转回 A，任务号看起来相同，代次却已不同，A 的旧请求仍会失败。 */
    stdin_generation++;
    if (previous)
        task_wake_input(previous);
}

/**
 * @brief 由内核指定标准输入的读者。成功换人会唤醒等输入的旧读者。
 * @param id 存活任务号，传 0 撤销指定。
 * @return 成功返回 0，任务不存在或已经退出返回 -ENOENT，原归属不变。
 */
int32_t oslab_task_set_stdin_owner(uint64_t id) {
    /* 只在检查通过后改变归属。0 用来清空记录，不需要查任务表。 */
    if (id && !task_live(id))
        return -OSLAB_ENOENT;
    change_stdin_owner(id);
    return 0;
}

/**
 * @brief 由内核给已就绪的孩子预约一条完成通知，这一步不移交前台。
 * @param owner 持有队列的存活任务号。
 * @param queue 已创建且没有未读记录的队列号。
 * @param child 处于 RUNNABLE 状态的子任务号。
 * @return 成功返回 0。任务状态不符返回 -EINVAL，队列号、所有权或预约冲突沿用队列层的负错误码。
 */
int32_t oslab_task_bind_completion(uint64_t owner, uint64_t queue, uint64_t child) {
    /* 这里预约的是已建任务。先确认孩子仍在就绪队列，避免给已经退出的任务预约通知。 */
    if (!task_live(owner) || !task_runnable(child))
        return -OSLAB_EINVAL;
    return mq_reserve_completion(owner, queue, child);
}

/**
 * @brief 删除完成队列时撤销通知。若孩子仍在前台且父任务仍存活，标准输入回到父任务手中。
 * @param owner 刚删除的队列所属的父任务号。
 * @param child 队列原先关联的子任务号，撤销通知不会结束它。
 */
void services_completion_cancelled(uint64_t owner, uint64_t child) {
    /* 父任务退出也会触发队列清理，因此不能无条件把前台交还给它。 */
    if (stdin_owner == child && task_live(owner))
        change_stdin_owner(owner);
}

/**
 * @brief 先让退出者交还前台，再发布退出结果，最后撤掉等待并销毁它创建的队列。
 * @param id 刚被标为退出的任务号。
 * @param status 任务表记录的退出状态，正常退出时为 exit 参数低 8 位。
 * @param reason 终止原因，决定完成通知报告正常状态还是异常终止。
 */
void services_task_exit(uint64_t id, int32_t status, uint32_t reason) {
    /* 先利用仍然存在的预约查出父任务，保证父任务收到通知时已经能读下一条命令。没有预约就清空前台。 */
    if (stdin_owner == id)
        change_stdin_owner(mq_foreground_parent(id));
    /* 用户异常在任务表中保留详细状态，完成通知则按约定统一报告 -1。 */
    mq_complete_task(id, reason == OSLAB_MQ_COMPLETION_REASON_TASK_TRAP ? -1 : status, reason);
    mq_task_exit(id);
}

/**
 * @brief 在时钟中断中替等待读取的任务暂存一个字节。真正写入用户页要等读者恢复执行。
 * @return 有等待者且已有字节、已请求唤醒时返回 true，没有等待者或没有字节时返回 false。
 */
bool services_poll_stdin(void) {
    /* 无人等待读取时不碰串口。上次暂存的字节还没取走时，也不能用下个字节覆盖它。 */
    if (!task_has_input_waiters())
        return false;
    if (input_byte < 0)
        input_byte = oslab_uart_try_get();
    if (input_byte < 0)
        return false;
    task_wake_input(stdin_owner);
    return true;
}

/**
 * @brief 把用户缓冲区的全部字节发到串口。先核对整段可读，避免第二页错误时第一页已经发出。
 * @param fd 标准输出为 1，标准错误为 2，两者都使用同一串口。
 * @param address 当前任务的源缓冲区首地址。
 * @param count 请求写出的字节数，0 表示不访问源地址。
 * @return 成功返回 count。描述符不合要求返回 -EBADF，地址回绕或不可读返回相应负错误码。
 */
int64_t write_output(uint64_t fd, uint64_t address, size_t count) {
    if (fd != 1 && fd != 2)
        return -OSLAB_EBADF;
    Space *space = task_current_space();
    int rc = user_validate(space, address, count, false);
    if (rc)
        return rc;
    /* 用定长内核数组分批中转，用户提供的长度再大也只占用 128 字节的中转空间。 */
    uint8_t bytes[128];
    for (size_t done = 0; done < count;) {
        /* 最后一批可能不足 128 字节，只复制和发送尚未处理的部分。 */
        size_t n = count - done;
        if (n > sizeof(bytes))
            n = sizeof(bytes);
        /* 验证和复制之间没有切换任务，已经验证过的映射若消失，说明内核状态出错。 */
        if (user_copy_in(space, bytes, address + done, n))
            kernel_fail("刚检查过的输出地址应当可读");
        uart_write(bytes, n);
        done += n;
    }
    return (int64_t)count;
}

/**
 * @brief 前台读者取到一个字节就返回，暂时没有输入则阻塞，不必等到缓冲区填满。
 * @param fd 标准输入的描述符，只接受 0。
 * @param address 用户缓冲区的首地址，非空请求需要整个区间可写。
 * @param count 缓冲区容量，单位为字节。0 仍检查身份，但不访问地址或串口。
 * @return 成功返回 1 或 0。没有当前任务返回 -EPERM，描述符错误或失去前台返回 -EBADF，地址错误沿用验证结果。
 */
int64_t read_input(uint64_t fd, uint64_t address, size_t count) {
    if (fd != 0)
        return -OSLAB_EBADF;
    uint64_t id = task_current_id();
    if (!id)
        return -OSLAB_EPERM;
    if (stdin_owner != id)
        return -OSLAB_EBADF;
    if (!count)
        return 0;

    /* 在第一次可能阻塞前记住代次。每次醒来先判断归属有无变化，再重新检查用户页。 */
    uint64_t generation = stdin_generation;
    for (;;) {
        /* 先查整个目的区，哪怕只有最后一页不可写也不能取走按键。 */
        int rc = user_validate(task_current_space(), address, count, true);
        if (rc)
            return rc;
        /* 中断可能已经取到一个字节，优先消费它。没有暂存数据才直接尝试读串口。 */
        if (input_byte < 0)
            input_byte = oslab_uart_try_get();
        if (input_byte >= 0) {
            uint8_t byte = (uint8_t)input_byte;
            if (user_copy_out(task_current_space(), address, &byte, 1))
                kernel_fail("刚检查过的输入地址应当可写");
            /* 确认已经交给用户以后才腾空暂存位置，字节 0 也能在这里正常返回。 */
            input_byte = -1;
            return 1;
        }
        /* 中断仍关着。从查看串口到登记等待之间，时钟不会抢先把字节取走。 */
        task_block_input();
        if (generation != stdin_generation)
            return -OSLAB_EBADF;
    }
}

/** @brief spawn 栈上的预约参数。只在创建任务的同步回调期间借用，回调结束后不再保留指针。 */
struct spawn_commit {
    uint64_t owner, queue; /**< owner 是发起启动的父任务号，queue 是它指定的完成队列号。 */
};

/**
 * @brief 程序装好后先预约队列，再移交前台，全部成功后创建者才让孩子进入就绪队列。
 * @param child 即将分给新任务的正任务号。
 * @param context 指向本次 spawn 栈上的 spawn_commit，回调返回前保持有效。
 * @return 成功返回 0。预约失败原样返回负错误码，输入归属不变，调用者收回新地址空间。
 */
static int commit_foreground(uint64_t child, void *context) {
    struct spawn_commit *c = context;
    /* 预约是最后一个可能失败的步骤。把输入移交放在它之后，失败时就不用再找回原来的读者。 */
    int rc = mq_reserve_completion(c->owner, c->queue, child);
    if (rc)
        return rc;
    change_stdin_owner(child);
    return 0;
}

/**
 * @brief 从 MiniFS 按名装载前台程序，安排其退出通知并返回新任务号。
 * @param f 父任务的陷阱帧。a0、a1 为程序名地址和字节数，a2 指向额外参数描述符数组，
 *   a3 是含程序名的参数总数，a4 是父任务的完成队列号。例如 cat notes 只有 notes 一项描述符，a3 为 2。
 * @return 成功返回正的子任务号。参数、队列、前台资格、文件或装载检查失败时返回负错误码，孩子不会运行。
 */
int64_t spawn(struct trap_frame *f) {
    uint64_t owner = task_current_id(), argc = f->x[13], name_length = f->x[11];
    if (!owner)
        return -OSLAB_EPERM;
    /* argc 包括程序名，允许 1 到 32 项。只有程序名时没有描述符数组，a2 必须为零。 */
    if (argc > OSLAB_USER_ARGC_MAX)
        return -OSLAB_E2BIG;
    if (!argc || (argc == 1 && f->x[12]) || !name_length)
        return -OSLAB_EINVAL;
    if (name_length > OSLAB_MINIFS_NAME_BYTES)
        return -OSLAB_ENAMETOOLONG;

    /* 先从父任务的空间取出文件名和额外参数。args 里的每个指针都要落在 bytes 内。 */
    uint8_t bytes[OSLAB_USER_ARG_TOTAL_BYTES_MAX];
    struct oslab_argument args[OSLAB_USER_ARGC_MAX];
    Space *space = task_current_space();
    int rc = user_copy_in(space, bytes, f->x[10], name_length);
    if (rc)
        return rc;
    /* 这里先拒绝非 ASCII 字节，稍后由 MiniFS 查找时核对首字符和标点规则。 */
    for (size_t i = 0; i < name_length; i++)
        if (bytes[i] >= 0x80)
            return -OSLAB_EINVAL;
    args[0] = (struct oslab_argument){bytes, name_length};

    /* 写栈时才补 NUL，这里检查 4096 字节上限时要把每一个 NUL 都算上。 */
    size_t total = name_length + 1;
    for (size_t i = 1; i < argc; i++) {
        /* argv[0] 已由程序名提供，所以第 i 个字符串对应数组下标 i - 1。相加前先防止地址回绕。 */
        size_t offset = (i - 1) * sizeof(struct oslab_spawn_arg);
        if (f->x[12] > UINT64_MAX - offset)
            return -OSLAB_EOVERFLOW;
        struct oslab_spawn_arg arg;
        rc = user_copy_in(space, &arg, f->x[12] + offset, sizeof(arg));
        if (rc)
            return rc;
        /* 保留字段必须为零。每个参数最多 255 字节，还要给它在总长中留一个终止字节。 */
        if (arg.reserved_zero)
            return -OSLAB_EINVAL;
        if (arg.length > OSLAB_USER_ARG_BYTES_MAX)
            return -OSLAB_ENAMETOOLONG;
        if (arg.length + 1 > sizeof(bytes) - total)
            return -OSLAB_E2BIG;
        /* 描述符中的 bytes 是另一个用户地址，不能直接传给装载器。复制后按 UTF-8 校验，允许空串，拒绝内嵌 NUL。 */
        uint8_t *start = bytes + total;
        rc = user_copy_in(space, start, arg.bytes, arg.length);
        if (rc)
            return rc;
        if (!valid_argument(start, arg.length))
            return -OSLAB_EINVAL;
        args[i] = (struct oslab_argument){start, arg.length};
        total += arg.length + 1;
    }

    /* 先检查队列，但暂时不预约。等成功装入程序后，才有可以绑定的任务号。 */
    uint64_t queue = f->x[14];
    rc = mq_validate_completion(owner, queue);
    if (rc)
        return rc;
    /* 只有当前前台任务有权移交输入。查到的 ELF 借自镜像，装载期间不会调度其他任务改写它。 */
    if (stdin_owner != owner)
        return -OSLAB_EBUSY;
    const uint8_t *elf;
    uint64_t length;
    rc = oslab_minifs_lookup(bytes, name_length, &elf, &length);
    if (rc)
        return rc;
    /* 回调在新任务入队前同步执行，可以借用这里的局部变量。false 允许退出后自动回收任务槽，
     * 退出结果另有完成队列保存。 */
    struct spawn_commit context = {owner, queue};
    uint64_t child = 0;
    rc = task_create_program(elf, length, argc, args, false, commit_foreground, &context,
                             &child);
    /* 内核直接创建时用 EAGAIN 表示槽满。用户的 spawn 把它计作 ENOMEM。 */
    if (rc == -OSLAB_EAGAIN)
        rc = -OSLAB_ENOMEM;
    return rc ? rc : (int64_t)child;
}

/**
 * @brief 启动第一个前台程序 shell。以后由 shell 根据输入的命令调用 spawn。
 * 装入可选程序失败仍可继续。必需的启动或调度步骤失败时报告内核错误，正常结束后关机，不再返回。
 */
_Noreturn void services_run_shell(void) {
    /* 先把链接进内核的镜像挂为本次运行的根，接下来运行的程序和 shell 共用这份可写镜像。 */
    services_mount_course();
    /* 测试已经结束。用普通的文件调用把 play 放进本次开机的镜像。 */
    if (teaching_run("install-play"))
        oslab_printf("没能装入 play，仍可以使用 shell 的其他命令。\n");
    const uint8_t *elf;
    uint64_t length, id;
    /** @brief 镜像中的程序名，同时作为首个用户参数。传给查找和装载时都要扣掉 C 字符串末尾的 NUL。 */
    static const uint8_t shell[] = "shell";
    if (oslab_minifs_lookup(shell, sizeof(shell) - 1, &elf, &length))
        kernel_fail("课程镜像里缺少 shell");
    /* 由内核直接创建并设为可等待，退出后保留结果供 join 读取。第一个程序没有父任务，也无需预约通知。 */
    struct oslab_argument arg = {shell, sizeof(shell) - 1};
    if (task_create_program(elf, length, 1, &arg, true, NULL, NULL, &id))
        kernel_fail("装载 shell 失败");
    if (oslab_task_set_stdin_owner(id))
        kernel_fail("无法把标准输入交给 shell");
    /* 先确定标准输入读者再启动时钟。shell 等待按键时，时钟轮询能唤醒它。 */
    timer_start();
    oslab_printf("OSLAB_INITIAL_TASK_READY\n");
    if (oslab_task_run())
        kernel_fail("运行 shell 失败");
    /* 调度器已没有就绪或阻塞任务。取出 shell 的退出信息，释放为 join 保留的任务槽。 */
    int32_t status;
    uint32_t reason;
    if (oslab_task_join(id, &status, &reason))
        kernel_fail("回收 shell 失败");
    /* 关中断并把下一次定时事件推到最远，避免关机输出期间再次进入时钟处理。 */
    irq_off();
    (void)oslab_sbi_time_set_timer(UINT64_MAX);
    oslab_printf("OSLAB_REFERENCE_EXIT status=%d\n", status);
    kernel_shutdown();
}
