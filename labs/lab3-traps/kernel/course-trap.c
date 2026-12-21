/* 每个程序都有自己的地址空间。S 态在执行结束后读回数据页，
 * 无需了解内核的陷阱帧格式，也不用把用户代码链接成 ELF。 */
#include "../../lab4-memory/sv39/memory.h"
#include "../../support/judge/protocol.h"
#include <stddef.h>

enum {
    CODE = 0x10000, STACK = 0x20000, DATA = 0x30000, PAGE = 4096,
    RW = OSLAB_MEM_USER | OSLAB_MEM_READ | OSLAB_MEM_WRITE,
    RX = OSLAB_MEM_USER | OSLAB_MEM_READ | OSLAB_MEM_EXEC,
    STIE = 1 << 5
};

extern int64_t oslab_course_input_copy(const char *, void *, size_t);
static uint8_t code[PAGE];
static uint64_t result[PAGE / sizeof(uint64_t)];

static int check(const char *id, int64_t value) {
    return oslab_judge_check_i64(id, oslab_judge_label(id), oslab_judge_expected(id), value);
}

static uint64_t now(void) {
    uint64_t t;
    __asm__ volatile("rdtime %0" : "=r"(t));
    return t;
}

static int64_t timer(uint64_t deadline) {
    register uint64_t a0 __asm__("a0") = deadline, a1 __asm__("a1") = 0;
    register uint64_t a6 __asm__("a6") = 0, a7 __asm__("a7") = 0x54494d45;
    __asm__ volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a6), "r"(a7) : "memory");
    return (int64_t)a0;
}

struct timer_sample {
    int64_t armed;
    uint64_t elapsed, pending, enabled;
};

static int32_t execute(void *space, struct oslab_user_result *end, struct timer_sample *sample) {
    if (!sample)
        return oslab_space_execute(space, CODE, STACK + PAGE, end);

    /* 平台时钟每毫秒走 10000 拍。从设定期限到采样结束都不打印。 */
    oslab_judge_text("[实验三] 1 ms 后触发时钟中断，用户程序循环两千万次。\n");
    uint64_t old, pending, enabled;
    __asm__ volatile("csrrs %0, sie, %1" : "=r"(old) : "r"((uint64_t)STIE) : "memory");
    uint64_t deadline = now() + 10000;
    sample->armed = timer(deadline);
    int32_t rc = oslab_space_execute(space, CODE, STACK + PAGE, end);
    sample->elapsed = now() >= deadline;
    __asm__ volatile("csrr %0, sip" : "=r"(pending));
    __asm__ volatile("csrr %0, sie" : "=r"(enabled));
    sample->pending = pending & STIE;
    sample->enabled = enabled & STIE;
    if (!(old & STIE)) {
        __asm__ volatile("csrc sie, %0" :: "r"((uint64_t)STIE) : "memory");
        (void)timer(UINT64_MAX);
    }
    return rc;
}

static int64_t fill(void *space, uint64_t va, const void *source) {
    int32_t rc = oslab_space_map_zeroed_range(space, va, 1, RW);
    if (rc)
        return rc;
    int64_t n = oslab_space_copy_out(space, va, source, PAGE);
    return n == PAGE ? 0 : (n < 0 ? n : -14);
}

static int64_t load_code(void *space) {
    /* 先写后执行。unmap 成功时页归调用者，重新映射失败就由我们归还。 */
    int64_t rc = fill(space, CODE, code);
    if (rc)
        return rc;
    uint64_t pa = 0;
    rc = oslab_space_unmap(space, CODE, &pa);
    if (rc)
        return rc;
    rc = oslab_space_map(space, CODE, pa, RX);
    if (rc)
        (void)oslab_page_free(pa);
    return rc;
}

static int run(const char *id, const char *input, struct timer_sample *sample) {
    oslab_judge_case_begin(3, "trap", id, NULL, "default", "main");
    for (unsigned i = 0; i < PAGE; ++i)
        code[i] = 0;
    for (unsigned i = 0; i < PAGE / sizeof(uint64_t); ++i)
        result[i] = UINT64_MAX;
    int64_t bytes = oslab_course_input_copy(input, code, PAGE);
    oslab_judge_signed_fact("程序字节数", bytes);
    if (!check("input", bytes > 0 && bytes <= PAGE)) {
        oslab_judge_case_end();
        return 0;
    }

    void *space = NULL;
    int64_t rc = oslab_space_create(&space);
    const char *step = "space.create";
    if (rc || !space) {
        if (!rc)
            rc = -22;
        goto failed;
    }
    check(step, rc);
    step = "map.code";
    rc = load_code(space);
    if (rc)
        goto release;
    check(step, rc);
    step = "map.stack";
    rc = oslab_space_map_zeroed_range(space, STACK, 1, RW);
    if (rc)
        goto release;
    check(step, rc);
    step = "map.result";
    rc = fill(space, DATA, result);
    if (rc)
        goto release;
    check(step, rc);

    struct oslab_user_result end = {-999, 99};
    step = "run.return";
    rc = execute(space, &end, sample);
    if (rc)
        goto release;
    check(step, rc);
    check("run.reason", end.reason);
    check("run.status", end.status);
    /* 先改掉内核里的初值，避免空实现谎报复制成功时把旧值当成程序输出。 */
    for (unsigned i = 0; i < PAGE / sizeof(uint64_t); ++i)
        result[i] = 0;
    step = "result.read";
    rc = oslab_space_copy_in(space, result, DATA, PAGE);
    if (rc != PAGE)
        goto release;
    check(step, rc);
    step = "space.destroy";
    rc = oslab_space_destroy(space);
    if (rc)
        goto failed;
    check(step, rc);
    return 1;

release:
    oslab_judge_signed_fact("出错后销毁地址空间", oslab_space_destroy(space));
failed:
    if (rc == -38) {
        oslab_judge_case_incomplete("UNIMPLEMENTED", oslab_judge_label(step));
    } else {
        check(step, rc);
        oslab_judge_case_end();
    }
    return 0;
}

void oslab_judge_lab_3_case_trap_registers_testcase(void) {
    if (!run("trap.registers", "lab3-traps/inputs/registers.bin", NULL))
        return;
    static const char *reg[] = {
        "x0", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0",
        "a1", "a2", "a3", "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5",
        "s6", "s7", "s8", "s9", "s10", "s11", "t3", "t4", "t5", "t6"
    };
    for (unsigned n = 1; n < 32; ++n)
        oslab_judge_check_u64(reg[n], oslab_judge_label(reg[n]),
                              (uint64_t)oslab_judge_expected(reg[n]), result[n]);
    oslab_judge_case_end();
}

void oslab_judge_lab_3_case_trap_sepc_testcase(void) {
    if (!run("trap.sepc", "lab3-traps/inputs/next.bin", NULL))
        return;
    check("next.store", result[0]);
    check("next.marker", result[1]);
    oslab_judge_case_end();
}

void oslab_judge_lab_3_case_trap_scause_testcase(void) {
    if (!run("trap.scause", "lab3-traps/inputs/fault.bin", NULL))
        return;
    check("fault.before", result[0]);
    check("fault.after", result[1]);
    oslab_judge_case_end();
}

void oslab_judge_lab_3_case_trap_bad_syscall_testcase(void) {
    if (!run("trap.bad-syscall", "lab3-traps/inputs/unknown.bin", NULL))
        return;
    check("call.1", result[0]);
    oslab_judge_case_end();
}

void oslab_judge_lab_3_case_trap_continuous_testcase(void) {
    if (!run("trap.continuous", "lab3-traps/inputs/continuous.bin", NULL))
        return;
    static const char *values[] = {"call.1", "call.2", "call.3"};
    static const char *markers[] = {"after.1", "after.2", "after.3"};
    for (unsigned n = 0; n < 3; ++n) {
        check(values[n], result[n]);
        check(markers[n], result[4 + n]);
    }
    oslab_judge_case_end();
}

void oslab_judge_lab_3_case_trap_s_timer_testcase(void) {
    struct timer_sample sample = {0};
    if (!run("trap.s-timer", "lab3-traps/inputs/timer.bin", &sample))
        return;
    check("timer.arm", sample.armed);
    check("timer.elapsed", sample.elapsed);
    check("timer.pending", sample.pending);
    check("timer.enabled", sample.enabled);
    check("loop.remaining", result[0]);
    check("loop.completed", result[1]);
    check("loop.limit", result[2]);
    check("loop.s0", result[3]);
    check("loop.a1", result[4]);
    oslab_judge_case_end();
}

void oslab_judge_lab_3_group_trap_testcase(void) {
    oslab_judge_lab_3_case_trap_registers_testcase();
    oslab_judge_lab_3_case_trap_sepc_testcase();
    oslab_judge_lab_3_case_trap_scause_testcase();
    oslab_judge_lab_3_case_trap_bad_syscall_testcase();
    oslab_judge_lab_3_case_trap_continuous_testcase();
    oslab_judge_lab_3_case_trap_s_timer_testcase();
}

void oslab_judge_lab_3_testcase(void) {
    oslab_judge_lab_3_group_trap_testcase();
}
