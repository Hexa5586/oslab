/** @file
 * @brief 就绪队列里只放任务槽号。队首的任务得到处理器，交出处理器时再决定是回队尾、等待，还是就此退出。
 */

#include "task.h"

/** @brief 每个任务保留 32 KiB 内核栈，容纳陷阱帧以及让出处理器时尚未返回的函数调用。 */
#define STACK_SIZE (32 * 1024)
/** @brief 暂不安排该事件。把固件的触发时刻推到计数器可表示的最大值。 */
#define INFINITE UINT64_MAX
/** @brief 一片处理器时间的长度，单位为 time 计数器的拍。本机 10000 拍为 1 毫秒。 */
#define QUANTUM UINT64_C(10000)
/** @brief 输入有等待者时每 10 毫秒检查一次串口。慢速模拟器上也应给用户任务留出运行时间。 */
#define INPUT_PERIOD UINT64_C(100000)

/** @brief 槽的生命周期。只有 RUNNABLE 占用就绪队列中的一个位置。 */
enum state {
    FREE,     /**< 空槽，可用于创建任务。结构清零后回到此状态。 */
    RUNNABLE, /**< 已排队，等待获得处理器。 */
    RUNNING,  /**< 正在使用处理器，也包括为它执行系统调用的时间。 */
    BLOCKED,  /**< 因 wait 所记的事件挂起，唤醒后才重新入队。 */
    EXITED,   /**< 终态已写入，尚未归还地址空间和任务槽。 */
};

/** @brief 仅在阻塞期间区分等待原因，避免错误的事件唤醒任务。 */
enum wait {
    WAIT_NONE,  /**< 当前没有等待事件。 */
    WAIT_TIMER, /**< 等待自己的绝对截止拍数。 */
    WAIT_QUEUE, /**< 等待消息到达或队列状态改变。 */
    WAIT_INPUT  /**< 等待标准输入可读或前台归属改变。 */
};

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

/** @brief 一条任务记录从创建成功保留到最终回收。换栈只改执行现场，用户页和内核栈继续归它。 */
struct task {
    uint64_t id,                            /**< 从 1 起分配的任务号，槽复用时更换。 */
        deadline;                           /**< 等待时钟时有效，记录 time 计数器的绝对拍数。 */
    enum state state;                       /**< 决定是否能入队、接受唤醒或被回收。 */
    enum wait wait;                         /**< 阻塞时要等的事件，唤醒时清为 WAIT_NONE。 */
    bool retain_until_join;                 /**< 置位时要等 join 取走退出结果才能清槽。 */
    int32_t status;                         /**< 退出状态，正常时为低八位退出码，异常时为 128 加异常码低八位。 */
    uint32_t reason;                        /**< 退出原因，1 表示 exit，2 表示用户同步异常。 */
    struct context context;                 /**< 调度到本槽时由汇编恢复的内核现场。 */
    struct loaded_program program;          /**< 任务私有地址空间和第一次进入 U 态所需的参数。 */
    _Alignas(16) uint8_t stack[STACK_SIZE]; /**< 内核栈向低地址增长，栈顶满足 16 字节对齐。 */
};

/** @brief 常驻任务表。队列只保存下标，移动队首不会移动任务栈。 */
static struct task tasks[TASK_CAPACITY];
/** @brief 正在运行的槽下标。调度器拿回处理器后置为 -1，槽 0 仍然有效。 */
static int current = -1;
/** @brief 下次创建成功要发的任务号。只使用有符号 64 位数的正值范围，保留负数给错误码。 */
static uint64_t next_id = 1;
/** @brief 环形就绪队列。下标定位任务表，和对外传递的任务号分开。 */
static unsigned ready[TASK_CAPACITY], /**< 从队首起连续 ready_length 个槽号有效。 */
    ready_head,                       /**< 下一次取出的位置，范围从 0 到 TASK_CAPACITY - 1。 */
    ready_length;                     /**< 队中任务数，等于容量时队列已满。 */
/** @brief 从 run 切出时保留的调度器现场。任务交出处理器时用它换回原栈。 */
static struct context boot_context;
/** @brief 调度循环是否已经进入。保持到 run 返回，防止嵌套调用覆盖 boot_context。 */
static bool started;
/** @brief 当前时间片的绝对结束拍数，未安排或已经到期时记 INFINITE。 */
static uint64_t quantum = INFINITE;
/** @brief 下一次轮询串口的绝对拍数。无人等待读取时撤销。 */
static uint64_t next_input = INFINITE;
/** @brief 时钟只在这里记录抢占请求。返回用户态前处理，主动换栈时也清除。 */
static bool expired;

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
 * @param argc 放入 a0 的参数个数。
 */
extern void oslab_task_enter(uint64_t entry, uint64_t sp, uint64_t kernel_sp, uint64_t argc)
    __attribute__((noreturn));

/**
 * @brief 按任务号查找仍占着槽的记录，包括尚未回收的退出任务。
 * @param id 本次启动内的任务号。
 * @return 找到时返回任务槽指针，回收后失效。过期或不存在的号返回 NULL。
 */
static struct task *find(uint64_t id) {
    /* 空槽清零后 id 也为零。先排除空槽，再看编号，避免把空槽当成任务。 */
    for (unsigned i = 0; i < TASK_CAPACITY; i++)
        if (tasks[i].state != FREE && tasks[i].id == id)
            return &tasks[i];
    return NULL;
}

/**
 * @brief 取得正在占用处理器的任务号。
 * @return 本次启动内唯一的正整数。控制权在内核调用者手中时返回 0。
 */
uint64_t task_current_id(void) {
    /* 槽 0 也会运行任务。用负下标区分空闲，再把内部下标换成对外的任务号。 */
    return current < 0 ? 0 : tasks[current].id;
}

/**
 * @brief 为当前任务的系统调用借用地址空间。
 * @return 任务正在运行时返回其空间，否则返回 NULL。借用者不得销毁它。
 */
Space *task_current_space(void) {
    /* 调度器使用启动页表，此时不能借用上一个任务的用户映射。 */
    return current < 0 ? NULL : tasks[current].program.space;
}

/**
 * @brief 判断能否以某个任务的身份继续操作。
 * @param id 要核对的任务号。
 * @return 就绪、运行或阻塞时为真。不存在或已退出时为假，即使尚未 join。
 */
bool task_live(uint64_t id) {
    /* find 也能找到等待回收的记录。先排除空指针，再排除已经写好退出结果的任务。 */
    struct task *t = find(id);
    return t && t->state != EXITED;
}

/**
 * @brief 检查任务是否正在就绪队列中等待调度。
 * @param id 要查找的任务号。
 * @return 仅 RUNNABLE 为真。已经在运行、尚未唤醒、已退出或查无此号均为假。
 */
bool task_runnable(uint64_t id) {
    /* 只有还在队列里的任务才匹配。任务出队后立即变成 RUNNING。 */
    struct task *t = find(id);
    return t && t->state == RUNNABLE;
}

/**
 * @brief 把一个已就绪且尚未排队的任务追加到队尾，队列已满说明状态有误。
 * @param slot 任务表中的有效槽下标，范围为 0 至 TASK_CAPACITY - 1。
 */
static void enqueue(unsigned slot) {
    if (ready_length == TASK_CAPACITY)
        kernel_fail("就绪队列溢出");
    /* 旧长度给出队尾离队首的距离。取模后，越过数组末端的位置会绕回开头。 */
    ready[(ready_head + ready_length++) % TASK_CAPACITY] = slot;
}

/**
 * @brief 在两个时刻相差不到半个计数周期的前提下判断是否到期。
 * @param now 当前绝对拍数。
 * @param deadline 待判断的绝对拍数。
 * @return 已到或已过期限为真。若还差一拍，无符号差为 UINT64_MAX，结果为假。
 */
static bool reached(uint64_t now, uint64_t deadline) {
    /* 相等时差为零，截止前一拍则回绕到全 1。用最高位区分这两种情况。 */
    return now - deadline < (UINT64_C(1) << 63);
}

/**
 * @brief 判断是否需要定期轮询串口。
 * @return 至少一个任务因等待标准输入而阻塞时为真。
 */
bool task_has_input_waiters(void) {
    /* 等待时钟或消息的任务无需检查串口。 */
    for (unsigned i = 0; i < TASK_CAPACITY; i++)
        if (tasks[i].state == BLOCKED && tasks[i].wait == WAIT_INPUT)
            return true;
    return false;
}

/**
 * @brief 从已有候选和新事件中选择下一次应触发的时刻。
 * @param now 同一轮比较所用的当前拍数。
 * @param a 已选的时刻，已到期的值已归并到 now。
 * @param b 新事件的绝对截止拍数。两项均可用 INFINITE 表示缺席。
 * @return 已到期返回 now，否则返回离现在更近的期限。没有事件返回 INFINITE。
 */
static uint64_t earlier(uint64_t now, uint64_t a, uint64_t b) {
    if (b == INFINITE)
        return a;
    if (reached(now, b))
        return now;
    /* 按还需等待的拍数比较。已到期的 b 在前面单独处理，以免相减得到巨大的无符号数。 */
    if (a == INFINITE || b - now < a - now)
        return b;
    return a;
}

/** @brief 时间片、睡眠和串口共用固件时钟。只提交最近一次的绝对时刻，设置失败则停机。 */
static void arm_event(void) {
    uint64_t now = ticks_now();
    /* 以时间片为首个候选，逐个并入正在按时钟睡眠的任务。 */
    uint64_t next = earlier(now, INFINITE, quantum);
    for (unsigned i = 0; i < TASK_CAPACITY; i++)
        if (tasks[i].state == BLOCKED && tasks[i].wait == WAIT_TIMER)
            next = earlier(now, next, tasks[i].deadline);

    /* 有人在等串口时，记住第一次约好的检查时刻。另一任务反复 yield 也不能把检查一路往后推。 */
    if (!task_has_input_waiters())
        next_input = INFINITE;
    else if (next_input == INFINITE)
        next_input = now + INPUT_PERIOD;
    next = earlier(now, next, next_input);
    /* 没有候选时 next 为 INFINITE，用同一次调用撤销之前的预约。 */
    if (oslab_sbi_time_set_timer(next).error)
        kernel_fail("无法设置下一次时钟中断");
}

/** @brief 轮到一个任务时才给它一整片。唤醒别人时不能给它续期。 */
static void new_quantum(void) {
    /* 先把一片的时长加到当前拍数上，再同其他事件的绝对期限比较。 */
    quantum = ticks_now() + QUANTUM;
    arm_event();
}

/** @brief 先关 S 态全局中断并约定首个期限，再设 sie.STIE。进入 U 态后时钟就能抢占。 */
void timer_start(void) {
    irq_off();
    new_quantum();
    /* 掩码 32 只打开第 5 位。这里还在设置内核现场，sstatus.SIE 保持为零。 */
    __asm__ volatile("csrs sie,%0" ::"r"(UINT64_C(32)) : "memory");
}

/** @brief 在调度器的栈上回收。只清理已经退出、也没有人要等它的任务。 */
static void reap(void) {
    for (unsigned i = 0; i < TASK_CAPACITY; i++) {
        struct task *t = &tasks[i];
        if ((int)i == current || t->state != EXITED || t->retain_until_join)
            continue;
        uint64_t sp;
        __asm__ volatile("mv %0,sp" : "=r"(sp));
        /* 清零一整个任务槽会连同栈一起擦掉。也不能拆掉 satp 仍指向的页表。 */
        if (sp >= (uintptr_t)t->stack && sp < (uintptr_t)t->stack + STACK_SIZE)
            kernel_fail("不能回收当前栈");
        if ((satp_read() & ((UINT64_C(1) << 44) - 1)) == t->program.space->root >> 12)
            kernel_fail("不能回收当前页表");
        /* 先解除任务持有标志，释放用户页和私有页表，最后才能清零槽让它重新分配。 */
        t->program.space->task_owned = false;
        if (space_destroy(t->program.space))
            kernel_fail("任务空间回收失败");
        memset(t, 0, sizeof *t);
    }
}

/** @brief 第一次切入时的 ra 指向这里。把内核栈顶交给 sscratch，汇编用入口和用户栈完成 sret。 */
static _Noreturn void task_entry(void) {
    struct task *t = &tasks[current];
    uint64_t sp;
    /* 此处已在任务的内核栈上。用户栈指针另取自装载结果，两者不能混用。 */
    __asm__ volatile("mv %0,sp" : "=r"(sp));
    oslab_task_enter(t->program.entry, t->program.sp, sp, t->program.argc);
}

/**
 * @brief 先找空槽、装好程序，完成可选的前台交接后才放入就绪队列。
 * @param elf 调用期间可读的内核 ELF 缓冲区。
 * @param length 文件的实际字节数。
 * @param argc 参数个数，0 表示无参数。
 * @param args 内核参数表，按长度借用到装载结束，argc 为 0 时可为 NULL。
 * @param joinable 为真时保留退出任务等 join，否则允许调度器自动回收。
 * @param commit 可为 NULL。否则入队前以候选任务号和 ctx 调用一次，返回非零则撤销装载。
 * @param ctx 原样交给 commit 的上下文，只需在回调期间有效。
 * @param out 接收非零任务号。非空时先清零，失败不留下可用的号。
 * @return 成功返回 0，槽满、编号耗尽、装载或回调失败返回负错误码。
 */
int task_create_program(const uint8_t *elf, size_t length, size_t argc,
                        const struct oslab_argument *args, bool joinable,
                        int (*commit)(uint64_t, void *), void *ctx, uint64_t *out) {
    if (!out)
        return -OSLAB_EINVAL;
    *out = 0;
    /* 先查资源和编号。即使用户文件很大，没空槽时也不必分配页。 */
    int slot = -1;
    for (unsigned i = 0; i < TASK_CAPACITY; i++)
        if (tasks[i].state == FREE) {
            slot = (int)i;
            break;
        }
    if (slot < 0)
        return -OSLAB_EAGAIN;
    if (!next_id || next_id > INT64_MAX)
        return -OSLAB_EOVERFLOW;
    /* 先在局部变量里接收装载结果。失败时不占用任务槽，也不消耗任务号。 */
    struct loaded_program program;
    int rc = elf_load(elf, length, argc, args, &program);
    if (rc)
        return rc;

    /* spawn 在这里预约完成通知并移交前台。失败时，用户页和页表还没交给任务槽。 */
    if (commit && (rc = commit(next_id, ctx))) {
        program.space->task_owned = false;
        if (space_destroy(program.space))
            kernel_fail("创建任务失败后，未能收回新地址空间");
        return rc;
    }
    /* 到这里才占用槽。把初始栈、返回点和程序一起填好，最后再入队。 */
    struct task *t = &tasks[slot];
    memset(t, 0, sizeof *t);
    t->id = next_id++;
    t->state = RUNNABLE;
    t->retain_until_join = joinable;
    t->program = program;
    /* 新任务从未调用过切换函数。先替它写好第一次 ret 要读的地址和栈顶。 */
    t->context =
        (struct context){.ra = (uintptr_t)task_entry, .sp = (uintptr_t)t->stack + STACK_SIZE};
    enqueue((unsigned)slot);
    *out = t->id;
    return 0;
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
    return task_create_program(elf, bytes, 0, NULL, true, NULL, NULL, out);
}

/**
 * @brief 用调用者给定的 argv 创建任务，字符串随程序复制到用户栈。
 * @param elf 调用期间可读的内核 ELF 缓冲区。
 * @param bytes 实际文件字节数，不能超过 INT64_MAX。
 * @param argc 参数个数，含 argv[0]，范围为 1 至 OSLAB_USER_ARGC_MAX。
 * @param args 至少包含 argc 项的内核参数表，字符串按字节计长，结尾的零由装载器补入。
 * @param out 可写的任务号位置。非空时先清零，成功才改为新号。
 * @return 成功返回 0，参数或资源检查失败、装载出错返回负错误码。
 */
int32_t oslab_task_create_args(const uint8_t *elf, uint64_t bytes, uint64_t argc,
                               const struct oslab_argument *args, uint64_t *out) {
    if (!out)
        return -OSLAB_EINVAL;
    /* 先消除调用者可能留下的旧任务号。 */
    *out = 0;
    if (!elf || bytes > INT64_MAX || argc < 1 || argc > OSLAB_USER_ARGC_MAX || !args)
        return -OSLAB_EINVAL;
    return task_create_program(elf, bytes, argc, args, true, NULL, NULL, out);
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
    struct task *t = find(id);
    if (!t || !t->program.space)
        return -OSLAB_ENOENT;
    /* 结果指向任务本身的空间，修改映射会影响接下来运行的程序。 */
    *out = t->program.space;
    return 0;
}

/**
 * @brief 就绪队列为空时区分暂时空闲和运行结束。
 * @return 还有任务在等事件为真。仅有空槽或退出任务时为假。
 */
static bool has_blocked(void) {
    /* 只要找到一个等待者，调度器就还不能宣布运行结束。 */
    for (unsigned i = 0; i < TASK_CAPACITY; i++)
        if (tasks[i].state == BLOCKED)
            return true;
    return false;
}

/**
 * @brief 在调用者的内核栈上调度。换栈前保持 SIE 关闭，避免半途被中断。
 * @param once 为真时只等队首任务交回处理器一次，否则一直运行到没有就绪或阻塞任务。
 * @return 本轮完成返回 0。嵌套进入或开始时没有可运行、可等待的任务则返回 -OSLAB_EBUSY。
 */
static int run(bool once) {
    /* 嵌套执行会覆盖外层的 boot_context。暂时没有队首但还有等待者时仍可进入。 */
    if (started)
        return -OSLAB_EBUSY;
    if (!ready_length && !has_blocked())
        return -OSLAB_EBUSY;
    started = true;
    for (;;) {
        if (!ready_length) {
            oslab_space_activate(NULL);
            if (!has_blocked())
                break;

            /* 先在 SIE 关闭时等。若打开中断后才等，唯一的唤醒可能早在 wfi 之前就处理完了。 */
            __asm__ volatile("wfi\ncsrsi sstatus,2\ncsrci sstatus,2" ::: "memory");
            continue;
        }
        /* 出队后同一槽不再占用队列位置。先切到对应页表，再让任务恢复内核栈。 */
        unsigned slot = ready[ready_head];
        ready_head = (ready_head + 1) % TASK_CAPACITY;
        ready_length--;
        current = (int)slot;
        struct task *t = &tasks[slot];
        t->state = RUNNING;
        oslab_space_activate(t->program.space);
        uint64_t sie;
        __asm__ volatile("csrr %0,sie" : "=r"(sie));
        /* 只在 sie.STIE 打开时计时，也允许仅靠主动 yield 练习切换。 */
        if (sie & 32)
            new_quantum();
        /* 从这一行出去，CPU 改用任务栈。等它让出、阻塞或结束，才会执行下一行。 */
        oslab_task_switch(&boot_context, &t->context);
        /* 已经切回调度器，才允许擦掉刚才使用过的任务栈。 */
        reap();
        if (once)
            break;
    }
    started = false;
    return 0;
}

/**
 * @brief 持续调度到所有任务结束，保留需要 join 的退出结果。
 * @return 成功返回 0，调度重入或起初没有待运行任务返回 -OSLAB_EBUSY。
 */
int32_t oslab_task_run(void) {
    /* false 关闭单轮限制。一个任务让出以后，循环会接着取下一个队首。 */
    return run(false);
}

/**
 * @brief 调度一个任务到它让出、阻塞、被抢占或退出。仅有等待者时先等到有任务就绪。
 * @return 成功返回 0，调度重入或起初没有待运行任务返回 -OSLAB_EBUSY。
 */
int32_t oslab_task_run_once(void) {
    /* true 让循环在第一次换回调用者的栈并完成回收后停止。 */
    return run(true);
}

/**
 * @brief 等待并回收指定任务。每轮只调度一次，目标结束就能取结果，无须等其他任务退出。
 * @param task_id 创建任务时返回的非零编号。
 * @param out_status 成功时写入退出码或 128 加异常码低八位。
 * @param out_reason 成功时写入 1 表示正常退出，2 表示用户异常。两个输出须独立可写。
 * @return 成功返回 0，参数、任务号或运行状态有误返回负错误码，保留两个输出。
 */
int32_t oslab_task_join(uint64_t task_id, int32_t *out_status, uint32_t *out_reason) {
    if (!out_status || !out_reason)
        return -OSLAB_EINVAL;
    struct task *t = find(task_id);
    if (!t)
        return -OSLAB_ENOENT;
    /* spawn 的孩子通常自动回收。现在先留住它，等待失败再恢复原来的决定。 */
    bool previous = t->retain_until_join;
    t->retain_until_join = true;
    /* 每次运行后重新看目标槽。此次交出处理器的可能是另一个任务。 */
    while (t->state != EXITED) {
        int rc = run(true);
        if (rc) {
            t->retain_until_join = previous;
            return rc;
        }
    }
    /* reap 会清空整个槽，先把两个结果复制到调用者的栈上。 */
    int32_t code = t->status;
    uint32_t cause = t->reason;
    t->retain_until_join = false;
    reap();
    *out_status = code;
    *out_reason = cause;
    return 0;
}

/** @brief 从任务栈回到调度器。下一次又轮到这个任务，才会从这里返回。 */
static void switch_current(void) {
    int slot = current;
    current = -1;
    /* 任务已经交出处理器。留下过期的时间片，空闲时就可能被同一时钟反复叫醒。 */
    quantum = INFINITE;
    expired = false;
    arm_event();
    /* 和只有一个任务时一样，run_once 返回后，调用者仍然用启动页表。 */
    oslab_space_activate(NULL);
    oslab_task_switch(&tasks[slot].context, &boot_context);
}

/** @brief 把当前任务排到队尾并切回调度器。即使队中只有自己，也等再次被选中才返回。 */
void task_yield_current(void) {
    /* 先入队再换栈。若先切走，调度器可能再也找不到这个任务。 */
    tasks[current].state = RUNNABLE;
    enqueue((unsigned)current);
    switch_current();
}

/**
 * @brief 登记阻塞原因，再切走。重新设置时钟时就能看见刚刚睡下的任务。
 * @param wait 本次唤醒要匹配的事件，不能为 WAIT_NONE。
 * @param deadline 睡眠时给定的绝对拍数，其他原因传 0。
 */
static void block(enum wait wait, uint64_t deadline) {
    struct task *t = &tasks[current];
    /* 保持当前栈和陷阱帧，等待期间不在就绪队列中占位。 */
    t->state = BLOCKED;
    t->wait = wait;
    t->deadline = deadline;
    switch_current();
}

/**
 * @brief 挂起已登记的接收者，待它被唤醒并重新获得处理器才返回。
 * @param queue 等待的队列号。mq.c 已保存队列和接收者的对应关系，这里只记等待原因。
 */
void task_block_queue(uint64_t queue) {
    /* 将队列号显式标成未使用。等待消息没有定时期限，所以第二个参数传 0。 */
    (void)queue;
    block(WAIT_QUEUE, 0);
}

/** @brief 把当前任务标成等待标准输入并切走。返回后还要重新检查输入归属和可读字节。 */
void task_block_input(void) {
    /* 这里的 0 不会触发定时唤醒。串口检查的时刻由所有读者共用。 */
    block(WAIT_INPUT, 0);
}

/**
 * @brief 让一个已阻塞的任务重新就绪，调用前须核对其等待原因。
 * @param slot 正在等待的任务槽下标。清除等待原因后，后续同一通知不会重复入队。
 */
static void wake_slot(unsigned slot) {
    /* 从此刻起计时和输入检查都应跳过这个槽，等它轮到时由调度器标为运行。 */
    tasks[slot].wait = WAIT_NONE;
    tasks[slot].state = RUNNABLE;
    enqueue(slot);
}

/**
 * @brief 尝试让消息接收者回到队尾，不立即切换处理器。
 * @param id 接收者任务号。无此任务或它已不在等队列时忽略。
 */
void task_wake(uint64_t id) {
    /* 编号和等待原因必须同时匹配，避免旧通知打断同一任务后来的睡眠。 */
    for (unsigned i = 0; i < TASK_CAPACITY; i++)
        if (tasks[i].id == id && tasks[i].state == BLOCKED && tasks[i].wait == WAIT_QUEUE) {
            wake_slot(i);
            return;
        }
}

/**
 * @brief 按任务号唤醒标准输入读者，使它能取字节或发现前台已经易主。
 * @param id 等待读取的任务号。只唤醒仍因输入而阻塞的任务。
 */
void task_wake_input(uint64_t id) {
    /* 原读者可能已经结束了那次 read。检查 WAIT_INPUT 可以避免重复入队。 */
    for (unsigned i = 0; i < TASK_CAPACITY; i++) {
        if (tasks[i].id == id && tasks[i].state == BLOCKED && tasks[i].wait == WAIT_INPUT) {
            wake_slot(i);
            return;
        }
    }
}

/**
 * @brief 保存退出结果并永久交出处理器。换回调用者的栈后才能回收本任务。
 * @param status 正常退出码，或 128 加同步异常码的低八位。
 * @param reason 正常退出为 1，用户异常为 2，供 join 区分状态的来源。
 */
_Noreturn void task_exit_current(int32_t status, uint32_t reason) {
    struct task *t = &tasks[current];
    /* 先写结果并标为 EXITED，让退出清理期间的查询也知道此任务不再存活。 */
    t->status = status;
    t->reason = reason;
    t->state = EXITED;
    t->wait = WAIT_NONE;
    /* 还在原来的栈上，先处理退出对其他任务的影响。栈的回收留给调度器。 */
    services_task_exit(t->id, status, reason);
    switch_current();
    kernel_fail("退出的任务不应再被调度");
}

/** @brief 处理这一拍已到期的睡眠和串口轮询。时间片用尽时先记下请求，等返回 U 态前再轮换。 */
void task_timer(void) {
    uint64_t now = ticks_now();
    unsigned woke = 0;
    for (;;) {
        /* 用 now 减去截止拍数，差越大说明到期越早。先唤醒它，期限相同则选任务号小的。 */
        int best = -1;
        for (unsigned i = 0; i < TASK_CAPACITY; i++)
            if (tasks[i].state == BLOCKED && tasks[i].wait == WAIT_TIMER &&
                reached(now, tasks[i].deadline)) {
                if (best < 0 || now - tasks[i].deadline > now - tasks[best].deadline ||
                    (tasks[i].deadline == tasks[best].deadline && tasks[i].id < tasks[best].id))
                    best = (int)i;
            }
        if (best < 0)
            break;
        wake_slot((unsigned)best);
        woke++;
    }
    /* 检查一次就撤销旧期限。若仍有人阻塞，arm_event 才会计算下一次检查时刻。 */
    if (next_input != INFINITE && reached(now, next_input)) {
        next_input = INFINITE;
        woke += services_poll_stdin();
    }
    /* 可以在同一拍既有人睡醒又有人用完时间片。先让睡醒者入队，再请求轮换。 */
    if (current >= 0 && quantum != INFINITE && reached(now, quantum)) {
        expired = true;
        quantum = INFINITE;
    }
    /* 空闲时一旦叫醒任务，调度器会为它设置新时间片。先撤去已触发的时钟。 */
    if (current < 0 && woke) {
        if (oslab_sbi_time_set_timer(INFINITE).error)
            kernel_fail("停止空闲计时失败");
    } else
        arm_event();
}

/**
 * @brief 检查即将恢复的特权级。时间片到期且准备回 U 态时，先让出处理器。
 * @param frame trap.S 尚未恢复的陷阱帧，sstatus 的 SPP 位为 0 表示返回用户态。
 */
void task_before_user_return(struct trap_frame *frame) {
    /* 返回 S 态时保留请求，避免在内核尚未完成本次操作时切走。 */
    if (!(frame->sstatus & 0x100) && expired) {
        task_yield_current();
    }
}

/**
 * @brief 按用户指定的秒和纳秒暂停当前任务，非零时长向上取整到整拍。
 * @param frame a0 指向 16 字节请求，a1 为可写的剩余时间地址或 0。两者都是用户地址。
 * @return 成功返回 0。地址、时长或换算有误时返回负错误码，不阻塞也不写回。
 */
int64_t task_sleep(struct trap_frame *frame) {
    Space *space = task_current_space();
    struct oslab_timespec request;
    /* 请求和可选的输出都是两个 64 位整数。先验证两段完整区间，再取请求副本。 */
    int rc = user_validate(space, frame->x[10], 16, false);
    if (rc)
        return rc;
    if (frame->x[11] && (rc = user_validate(space, frame->x[11], 16, true)))
        return rc;
    if ((rc = user_copy_in(space, &request, frame->x[10], 16)))
        return rc;
    if (request.seconds < 0 || request.nanoseconds < 0 || request.nanoseconds >= 1000000000)
        return -OSLAB_EINVAL;
    /* 零时长直接成功，既不让出处理器，也不改写可选的剩余时间。 */
    if (!request.seconds && !request.nanoseconds)
        return 0;
    uint64_t seconds = (uint64_t)request.seconds, nanos = (uint64_t)request.nanoseconds;

    /* 本机一拍是 100 纳秒。哪怕只多一纳秒，也要再等一拍。 */
    uint64_t fraction = (nanos + 99) / 100, now = ticks_now();
    /* 先预留纳秒部分所占的拍数，再用除法求整秒上限，避免乘法溢出后才判断。 */
    if (seconds > (UINT64_MAX - fraction) / 10000000)
        return -OSLAB_EOVERFLOW;
    uint64_t duration = seconds * 10000000 + fraction;
    /* 期限比较只在半个计数周期内有效。还要确保当前拍数加上时长不溢出。 */
    if (duration >= (UINT64_C(1) << 63) || now > UINT64_MAX - duration)
        return -OSLAB_EOVERFLOW;
    block(WAIT_TIMER, now + duration);
    /* 能从 block 返回，说明时间已到，原任务也已重新得到处理器。剩余时长为零。 */
    if (frame->x[11]) {
        /* 按两个 64 位字段依次写回秒和纳秒。 */
        const uint64_t zero[2] = {0, 0};
        if (user_copy_out(task_current_space(), frame->x[11], zero, 16))
            kernel_fail("睡眠剩余时间写回失败");
    }
    return 0;
}
