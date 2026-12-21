/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 在内核里装载并试跑随课程提供的用户程序。
 */
#ifndef OSLAB_TEACHING_KERNEL_C_H
#define OSLAB_TEACHING_KERNEL_C_H
#include <oslab/framework.h>
#include <oslab/lab_api.h>

/**
 * @brief 计算一个试跑参数的正文长度。
 * @param[in] text 非空指针，须可读到结尾的 NUL。允许空串。
 * @return 不含末尾 NUL 的字节数。
 */
static inline size_t teaching_length(const char *text) {
    size_t n = 0;
    while (text[n]) ++n;
    return n;
}

/**
 * @brief 逐字节判断两个试跑名是否相同。
 * @param[in] a 第一个以 NUL 结尾的非空字符串指针。
 * @param[in] b 第二个以 NUL 结尾的非空字符串指针。
 * @return 两个名称完全相同返回 1，否则返回 0。
 */
static inline int teaching_equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

/**
 * @brief 按课程输入名称找 ELF，创建一个任务，暂不调度。
 * @param[in] name 非空、以 NUL 结尾的完整逻辑名，例如 `teaching/services.elf`。
 * @param[in] argc 数组项数。这个 C 辅助函数只留了 4 个描述符，允许 0 到 4 项。0 表示改用无参数入口。
 * @param[in] argv 含 `argc` 个字符串指针的数组，包含调用者提供的第 0 项。每项是最多 255 字节的 UTF-8 正文，后接 NUL。无参数可传 `NULL`。
 * @param[out] task 非空、对齐且可写的任务号地址。仅当返回 0 时才读这里的值。
 * @return 成功返回 0。找不到非空文件、复制失败或参数超过 4 项返回 `-22`，分配临时缓冲区失败返回 `-12`，创建失败传回内核错误码。
 * @note 进入任务创建函数前就失败时不写任务号。创建返回后，辅助函数立即释放临时 ELF。
 */
static inline int32_t teaching_create(const char *name, uint64_t argc,
                                     const char *const *argv, uint64_t *task) {
    size_t bytes = 0;
    for (size_t i = 0; i < oslab_course_input_count(); ++i) {
        if (teaching_equal(oslab_course_input_name(i), name)) {
            bytes = oslab_course_input_size(i);
            break;
        }
    }
    if (bytes == 0 || argc > 4) return -22;
    uint8_t *elf = oslab_heap_alloc(bytes, 16);
    if (elf == NULL) return -12;
    int32_t rc = -22;
    if (oslab_course_input_copy(name, elf, bytes) == (int64_t)bytes) {
        if (argc == 0) rc = oslab_task_create(elf, bytes, task);
        else {
            struct oslab_argument args[4];
            for (uint64_t i = 0; i < argc; ++i) {
                args[i].bytes = (const uint8_t *)argv[i];
                args[i].length = teaching_length(argv[i]);
            }
            rc = oslab_task_create_args(elf, bytes, argc, args, task);
        }
    }
    /* create 返回时，内核必须已经复制完所需的字节。 */
    oslab_heap_free(elf);
    return rc;
}

/**
 * @brief 把任务号或队列号写成无符号十进制字符串。
 * @param[in] value 可取整个 64 位无符号范围，最多 20 位十进制数。
 * @param[out] out 至少 21 字节的可写数组，含一个结尾 NUL。
 */
static inline void teaching_decimal(uint64_t value, char out[21]) {
    char reverse[20];
    size_t n = 0;
    do { reverse[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    for (size_t i = 0; i < n; ++i) out[i] = reverse[n - i - 1];
    out[n] = '\0';
}

/**
 * @brief 在没有其他任务的内核里试跑一组程序，核对结果并回收已创建的任务和队列。
 * @param[in] mode 以 NUL 结尾的非空试跑名，按字节精确匹配。
 * 可选 `hello`、`cat`、`cat-notes`、`frame`、`heap`、`yield`、`timer`、`sleep`、`read`、
 * `files`、`files-rw`、`ls`、`stat-notes`、`rename-notes`、`mq-fifo`、`mq`、`install-play` 或 `graphics`。
 * @return 步骤及退出结果均符合预期返回 0。未知名称返回 `-22`，退出状态不符返回 `-1`。有多个错误时返回第一个。
 * @note `cat` 故意不给文件名，预期退出值是 2，其他模式预期为 0。
 * @pre 先准备所选程序需要的内核服务。`read` 需要从终端输入一个字节。
 */
static inline int32_t teaching_run(const char *mode) {
    uint64_t tasks[2] = {0}, queues[2] = {0};
    unsigned task_count = 0, queue_count = 0;
    int32_t rc = 0;
    /* 同一个 cat，无参数时打印用法并 exit(2)，有文件名时正常读完 exit(0)。 */
    const char *cat = "lab11-integration/assets/cat.elf";
    const int32_t expected = teaching_equal(mode, "cat") ? 2 : 0;

    if (teaching_equal(mode, "hello") || teaching_equal(mode, "cat") ||
        teaching_equal(mode, "heap") || teaching_equal(mode, "files") ||
        teaching_equal(mode, "install-play") || teaching_equal(mode, "graphics")) {
        const char *name = "teaching/services.elf";
        if (teaching_equal(mode, "hello")) name = "teaching/hello-c.elf";
        if (teaching_equal(mode, "cat")) name = cat;
        if (teaching_equal(mode, "files")) name = "teaching/files.elf";
        if (teaching_equal(mode, "graphics")) name = "teaching/graphics.elf";
        if (teaching_equal(mode, "install-play")) name = "teaching/install-play.elf";
        rc = teaching_create(name, 0, NULL, &tasks[0]);
        if (rc == 0) task_count = 1;
    } else if (teaching_equal(mode, "frame")) {
        const char *args[] = {"graphics", "frame"};
        rc = teaching_create("teaching/graphics.elf", 2, args, &tasks[0]);
        if (rc == 0) task_count = 1;
    } else if (teaching_equal(mode, "cat-notes")) {
        const char *args[] = {"cat", "notes"};
        rc = teaching_create(cat, 2, args, &tasks[0]);
        if (rc == 0) task_count = 1;
    } else if (teaching_equal(mode, "ls") || teaching_equal(mode, "stat-notes") ||
               teaching_equal(mode, "rename-notes")) {
        /* 直接把参数放到用户栈，不依赖下一章的 spawn。改名后请在同一次挂载中再看 ls。 */
        const char *list[] = {"ls", "-l"};
        const char *info[] = {"stat", "notes"};
        const char *move[] = {"mv", "notes", "hello.txt"};
        if (teaching_equal(mode, "ls"))
            rc = teaching_create("teaching/ls.elf", 2, list, &tasks[0]);
        else if (teaching_equal(mode, "stat-notes"))
            rc = teaching_create("teaching/stat.elf", 2, info, &tasks[0]);
        else
            rc = teaching_create("teaching/mv.elf", 3, move, &tasks[0]);
        if (rc == 0) task_count = 1;
    } else if (teaching_equal(mode, "files-rw")) {
        const char *args[] = {"files", "readback"};
        rc = teaching_create("teaching/files.elf", 2, args, &tasks[0]);
        if (rc == 0) task_count = 1;
    } else if (teaching_equal(mode, "mq-fifo")) {
        const char *args[] = {"services", "mq-fifo"};
        rc = teaching_create("teaching/services.elf", 2, args, &tasks[0]);
        if (rc == 0) task_count = 1;
    } else if (teaching_equal(mode, "mq")) {
        for (unsigned i = 0; i < 2 && rc == 0; ++i) {
            rc = oslab_mq_create(0, &queues[i]);
            if (rc == 0) ++queue_count;
        }
        char request[21], reply[21];
        teaching_decimal(queues[0], request);
        teaching_decimal(queues[1], reply);
        const char *args[] = {"services", "mq-recv", request, reply};
        if (rc == 0) rc = teaching_create("teaching/services.elf", 4, args, &tasks[0]);
        if (rc == 0) {
            task_count = 1;
            /* 让接收者先有机会运行，此时还没有发送者。 */
            rc = oslab_task_run_once();
        }
        args[1] = "mq-send";
        if (rc == 0) rc = teaching_create("teaching/services.elf", 4, args, &tasks[1]);
        if (rc == 0) task_count = 2;
    } else if (teaching_equal(mode, "yield") || teaching_equal(mode, "timer") ||
               teaching_equal(mode, "sleep") || teaching_equal(mode, "read")) {
        /* A 睡眠时让 B 继续计算。 */
        const char *a[] = {"services", mode, "A"};
        const char *b[] = {"services", teaching_equal(mode, "sleep") ? "timer" : mode, "B"};
        rc = teaching_create("teaching/services.elf", 3, a, &tasks[0]);
        if (rc == 0) {
            task_count = 1;
            rc = teaching_create("teaching/services.elf", 3, b, &tasks[1]);
        }
        if (rc == 0) {
            task_count = 2;
            /* 两个任务都创建好以后才把输入交给 A。 */
            if (teaching_equal(mode, "read")) rc = oslab_task_set_stdin_owner(tasks[0]);
            if (rc == 0) rc = oslab_task_run_once();
        }
    } else {
        return -22;
    }

    if (rc == 0) rc = oslab_task_run();
    if (rc != 0) {
        /* 若 A 已在等输入，让这次等待结束，随后才能回收。 */
        if (teaching_equal(mode, "read") && task_count == 2) (void)oslab_task_set_stdin_owner(0);
        /* 准备发送者失败时，先删队列，接收者才能结束等待。 */
        for (unsigned i = 0; i < queue_count; ++i) (void)oslab_mq_destroy(0, queues[i]);
        queue_count = 0;
    }
    for (unsigned i = 0; i < task_count; ++i) {
        int32_t status = 0;
        uint32_t reason = 0;
        int32_t joined = oslab_task_join(tasks[i], &status, &reason);
        oslab_printf("[%s] join=%d reason=%u status=%d\n", mode, joined, reason, status);
        if (rc == 0) rc = joined;
        if (rc == 0 && (status != expected || reason != 1)) rc = -1;
    }
    for (unsigned i = 0; i < queue_count; ++i) {
        int32_t removed = oslab_mq_destroy(0, queues[i]);
        if (rc == 0) rc = removed;
    }
    return rc;
}
#endif
