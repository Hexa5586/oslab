/* 每次 run_once 返回以后，借用任务空间读计数和阶段。 */
#include "../lab5-elf/course-elf.h"
#include "cases.h"
#include <stddef.h>
struct user_result {
  uint64_t entered, progress, phase, done, cookie, before_ticks, after_ticks, read_return,
      byte, command, tail_error;
};
extern const char *oslab_judge_core_services_block_reason(void);
static int sample(void *space, uint64_t va, struct user_result *out) {
  int64_t rc = oslab_space_copy_in(space, out, va, sizeof *out);
  if (rc != (int64_t)sizeof *out) {
    oslab_judge_signed_fact("user_result_copy", rc);
    return 0;
  }
  return 1;
}
static int run_round(unsigned count, void *spaces[2],
                     const struct scheduler_program *program,
                     struct user_result actual[2]) {
  int rc = oslab_task_run_once();
  if (rc) {
    oslab_judge_signed_fact("run_once_return", rc);
    return 0;
  }
  int copied = 1;
  for (unsigned i = 0; i < count; ++i)
    copied &= sample(spaces[i], program[i].result_va, &actual[i]);
  return copied;
}
/* 用户程序需要 rdtime。退出用例时恢复调用者的 scounteren。 */
static uint64_t enable_user_time(void) {
  uint64_t previous;
  __asm__ volatile("csrr %0,scounteren" : "=r"(previous));
  uint64_t next = previous | UINT64_C(2);
  __asm__ volatile("csrw scounteren,%0" ::"r"(next) : "memory");
  return previous;
}
static void restore_user_time(uint64_t previous) {
  __asm__ volatile("csrw scounteren,%0" ::"r"(previous) : "memory");
}
static void check(const char *id, uint64_t actual) {
  oslab_judge_check_u64(id, oslab_judge_label(id), oslab_judge_expected(id), actual);
}

static int signal(void *space, uint64_t va, uint64_t command) {
  int64_t rc = oslab_space_copy_out(space, va + offsetof(struct user_result, command),
                                    &command, sizeof command);
  if (rc != (int64_t)sizeof command)
    oslab_judge_signed_fact("command_copy", rc);
  return rc == (int64_t)sizeof command;
}

static int with_args(const uint8_t *file, uint64_t bytes, unsigned role, uint64_t *task) {
  /* 字符串按长度提供。最后一项是空串，任务创建后即可改写原缓冲。 */
  uint8_t args[] = {'e', 'x', 'i', 't', 0xe4, 0xb8, 0xad, role ? 'B' : 'A'};
  struct oslab_argument argv[] = {{args, 4}, {args + 4, 3}, {args + 7, 1}, {NULL, 0}};
  int rc = oslab_task_create_args(file, bytes, 4, argv, task);
  for (unsigned i = 0; i < sizeof args; ++i)
    ((volatile uint8_t *)args)[i] = '?';
  return rc;
}

static int join_one(uint64_t task, unsigned role, int expected) {
  int32_t status = -1;
  uint32_t reason = 0;
  int rc = oslab_task_join(task, &status, &reason);
  oslab_judge_fact("course_role", role);
  oslab_judge_signed_fact("actual_join_return", rc);
  oslab_judge_signed_fact("actual_exit_status", status);
  oslab_judge_fact("actual_exit_reason", reason);
  if (rc)
    oslab_elf_course_stop("join 未回收目标任务，后续用例无法继续");
  return !rc && status == expected && reason == 1;
}

static void returned(const char *key, int64_t value) {
  oslab_judge_check_i64(key, oslab_judge_label(key), oslab_judge_expected(key), value);
}

static int released(uint64_t task, unsigned role) {
  int32_t status = -9;
  uint32_t reason = 77;
  void *out = &status;
  int rc = oslab_task_join(task, &status, &reason);
  returned(role ? "join.again-b" : "join.again-a", rc);
  int lookup = oslab_task_address_space(task, &out);
  returned(role ? "space.gone-b" : "space.gone-a", lookup);
  return status == -9 && reason == 77 && out == &status;
}

static void run_case(unsigned index, unsigned language) {
  const struct scheduler_case *row = &cases[index];
  int controlled = index == 0 || index == 1 || index == 5;
  const struct scheduler_program *program = row->programs[language];
  const char *variant = language ? "Rust" : "C";
  oslab_judge_case_begin(7, "scheduler", row->id, row->name, variant, "main");
  const char *blocked = oslab_elf_course_blocked();
  if (!blocked)
    blocked = oslab_judge_core_services_block_reason();
  if (blocked) {
    oslab_judge_case_incomplete("PREREQUISITE", blocked);
    return;
  }
  int rc = oslab_elf_course_warm();
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "PREREQUISITE",
                                "请先检查无参任务的创建、运行和回收");
    return;
  }
  uint8_t *file = oslab_heap_alloc(COURSE_ELF_MAX, 16);
  if (!file) {
    oslab_judge_case_incomplete("INVALID", "课程固定堆不足以准备调度ELF");
    return;
  }
  uint64_t before = 0, after = 0, tasks[2] = {0}, counter = enable_user_time();
  void *spaces[2] = {0};
  struct user_result actual[2] = {{0}}, first[2] = {{0}};
  rc = oslab_elf_course_capacity(&before);
  if (rc) {
    oslab_judge_case_incomplete(rc == -38 ? "UNIMPLEMENTED" : "FAIL",
                                "调度前普通页容量查询失败");
    goto free;
  }
  int created = 1, borrowed = 1;
  int joined = 1;
  unsigned remaining = row->count;
  for (unsigned i = 0; i < row->count; ++i) {
    int64_t bytes = oslab_course_input_copy(program[i].path, file, COURSE_ELF_MAX);
    if (bytes <= 0)
      rc = -22;
    else if (index == 6)
      rc = with_args(file, (uint64_t)bytes, i, &tasks[i]);
    else
      rc = oslab_task_create(file, (uint64_t)bytes, &tasks[i]);
    oslab_judge_fact("course_role", i);
    oslab_judge_signed_fact("create_return", rc);
    oslab_judge_fact("actual_task_id", tasks[i]);
    if (rc) {
      created = 0;
      break;
    }
    rc = oslab_task_address_space(tasks[i], &spaces[i]);
    if (rc)
      borrowed = 0;
  }
  if (!created && rc == -38 && !tasks[0]) {
    oslab_judge_case_incomplete("UNIMPLEMENTED", "创建任务时返回了 -38");
    goto free;
  }
  check("tasks.create", (uint64_t)created);
  check("spaces.borrow", (uint64_t)borrowed);
  if (!created || !borrowed) {
    if (tasks[0])
      oslab_elf_course_stop("只创建了部分任务，无法继续本次调度");
    oslab_judge_case_incomplete("FAIL", "任务创建或地址空间查询失败");
    goto free;
  }
  if (index == 4) {
    rc = oslab_task_set_stdin_owner(tasks[0]);
    oslab_judge_check_i64("input.owner", oslab_judge_label("input.owner"),
                          oslab_judge_expected("input.owner"), rc);
  }
  int rounds = 1;
  uint64_t observed_rounds = 0;
  if (index != 6) {
    oslab_judge_text("[调度] 开始运行。每次 run_once 返回后读用户程序的进度。\n");
    if (index == 0) {
      int partial = 0, peer = 0;
      while (rounds && !actual[0].done && !(partial && peer)) {
        rounds = run_round(row->count, spaces, program, actual);
        ++observed_rounds;
        partial |= actual[0].entered == 1 && actual[0].progress > 0 && !actual[0].done;
        peer |= !actual[0].done && actual[1].progress > 0;
      }
      check("preempt.partial", (uint64_t)partial);
      check("preempt.peer_progress", (uint64_t)peer);
    } else if (index == 1 || index == 5) {
      int partial = 0, twoway = 0;
      while (rounds && !actual[0].done && !actual[1].done && !partial) {
        rounds = run_round(row->count, spaces, program, actual);
        ++observed_rounds;
        partial = actual[0].progress > 0 && actual[1].progress > 0 && !actual[0].done &&
                  !actual[1].done;
      }
      first[0] = actual[0];
      first[1] = actual[1];
      while (rounds && partial && !twoway && !(actual[0].done && actual[1].done)) {
        rounds = run_round(row->count, spaces, program, actual);
        ++observed_rounds;
        twoway = actual[0].progress > first[0].progress &&
                 actual[1].progress > first[1].progress;
      }
      check("rr.partial", (uint64_t)partial);
      check("rr.twoway", (uint64_t)twoway);
      if (index == 5) {
        struct oslab_mapping a = {0}, b = {0};
        int independent = program[0].result_va == program[1].result_va &&
                          oslab_space_lookup(spaces[0], program[0].result_va, &a) == 0 &&
                          oslab_space_lookup(spaces[1], program[1].result_va, &b) == 0 &&
                          (a.physical & ~UINT64_C(4095)) != (b.physical & ~UINT64_C(4095));
        check("space.independent", (uint64_t)independent);
      }
    } else {
      /* 用户写标记和执行 ecall 之间也可能被抢占。这里只确认已请求等待。 */
      while (rounds && actual[0].phase == 0 && !actual[0].done) {
        rounds = run_round(row->count, spaces, program, actual);
        ++observed_rounds;
      }
      if (index == 2 || index == 4) {
        /* B 等到 A 写下等待标记后才开始计算。 */
        rounds &= signal(spaces[1], program[1].result_va, 1);
        if (!rounds) {
          oslab_elf_course_stop("无法通知 B 开始，请检查 run_once 和结果页复制");
          oslab_judge_case_incomplete("FAIL", oslab_elf_course_blocked());
          goto free;
        }
      }
      if (index == 2 || index == 3) {
        int pending = actual[0].phase == 1 && !actual[0].done &&
                      actual[0].before_ticks != 0 && actual[0].after_ticks == 0;
        check("sleep.pending", (uint64_t)pending);
        /* 仍在两个回合之间读 B 的进度。若在写时标前被抢占，跑完再核对。 */
        while (index == 2 && rounds && pending && !actual[1].after_ticks &&
               !actual[1].done && actual[0].phase == 1 && !actual[0].done) {
          rounds = run_round(row->count, spaces, program, actual);
          ++observed_rounds;
        }
      } else if (index == 4) {
        int pending = actual[0].phase == 1 && !actual[0].done;
        while (rounds && pending && !actual[1].done && actual[0].phase == 1 &&
               !actual[0].done) {
          rounds = run_round(row->count, spaces, program, actual);
          ++observed_rounds;
        }
        check("input.pending", (uint64_t)pending);
        check("input.peer", actual[0].phase == 1 && !actual[0].done &&
                                actual[1].done == 1 &&
                                actual[1].progress == program[1].total);
        oslab_judge_text("[调度] 先 join(B)，它返回后才会给 A 发送 q。\n");
        if (!signal(spaces[1], program[1].result_va, 2)) {
          oslab_elf_course_stop("无法通知 B 退出，请检查向用户空间复制数据的操作");
          oslab_judge_case_incomplete("FAIL", oslab_elf_course_blocked());
          goto free;
        }
        joined = join_one(tasks[1], 1, 0);
        remaining = 1; /* B 的地址空间已失效。保留最后一次读到的进度。 */
        check("input.join", joined && sample(spaces[0], program[0].result_va, &actual[0]) &&
                                actual[0].phase == 1 && !actual[0].done);
        if (!actual[0].done && actual[0].phase == 1) {
          static const uint8_t byte = 'q';
          oslab_judge_text("[调度] B 已退出。向串口送入一个 q，A 最多可读四个字节。\n");
          oslab_judge_input_uart(&byte, 1);
        }
      }
    }
    if (controlled) {
      for (unsigned i = 0; i < row->count; ++i) {
        if (!signal(spaces[i], program[i].result_va, 1)) {
          oslab_elf_course_stop("无法通知计数程序退出，请检查向用户空间复制数据的操作");
          oslab_judge_case_incomplete("FAIL", oslab_elf_course_blocked());
          goto free;
        }
      }
    }
    oslab_judge_fact("observed_rounds", observed_rounds);
    check("rounds.real", (uint64_t)rounds);
  }
  oslab_judge_text("[调度] 调用 run，等其余任务退出。\n");
  rc = oslab_task_run();
  oslab_judge_check_i64("task.run", oslab_judge_label("task.run"),
                        oslab_judge_expected("task.run"), rc);
  int totals = 1;
  for (unsigned i = 0; i < row->count; ++i) {
    int read = i >= remaining || sample(spaces[i], program[i].result_va, &actual[i]);
    if (index == 6)
      check(i ? "argv.b" : "argv.a", actual[i].entered ? actual[i].phase : 5);
    oslab_judge_fact("course_role", i);
    oslab_judge_fact("user_progress", actual[i].progress);
    oslab_judge_fact("user_done", actual[i].done);
    oslab_judge_fact("user_cookie", actual[i].cookie);
    totals &= read && actual[i].entered == 1 && actual[i].done == 1 &&
              (controlled ? actual[i].progress > 0 && actual[i].command == 1
                          : actual[i].progress == program[i].total) &&
              actual[i].cookie == program[i].cookie;
  }
  check("user.totals", (uint64_t)totals);
  if (index == 2 || index == 3) {
    /* A 和 B 在同一个时钟上记时。比较事件发生的时刻，不把复制结果的耗时算进去。 */
    const uint64_t duration = UINT64_C(2000000); /* 200 ms × 10 MHz */
    uint64_t start = actual[0].before_ticks;
    if (index == 2) {
      uint64_t first = actual[1].after_ticks;
      oslab_judge_fact("sleep_begin_ticks", start);
      oslab_judge_fact("peer_first_progress_ticks", first);
      check("sleep.peer", actual[1].progress > 0 && first >= start && first - start < duration);
    }
    uint64_t elapsed = actual[0].after_ticks - start;
    oslab_judge_fact("actual_sleep_ticks", elapsed);
    check("sleep.not_early", actual[0].read_return == 0 && actual[0].phase == 2 &&
                                 actual[0].after_ticks >= start && elapsed >= duration);
  }
  if (index == 4) {
    check("input.resumed", actual[0].phase == 2);
    returned("input.count", (int64_t)actual[0].read_return);
    check("input.byte", actual[0].byte);
    check("input.tail", actual[0].tail_error);
  }
  for (unsigned i = 0; i < remaining; ++i)
    joined &= join_one(tasks[i], i, index == 6 ? 23 : 0);
  check("task.joins", joined);
  if (index == 6) {
    int gone = released(tasks[0], 0);
    gone &= released(tasks[1], 1);
    check("join.released", gone);
  }
  rc = oslab_elf_course_capacity(&after);
  oslab_judge_check_i64("pages.query", oslab_judge_label("pages.query"),
                        oslab_judge_expected("pages.query"), rc);
  oslab_judge_check_u64("pages.restored", oslab_judge_label("pages.restored"), before,
                        after);
  oslab_judge_case_end();
free:
  restore_user_time(counter);
  oslab_heap_free(file);
}
#define ENTRY(index, slug)                                                                 \
  void oslab_judge_lab_7_case_##slug##_C_testcase(void) { run_case(index, 0); }            \
  void oslab_judge_lab_7_case_##slug##_Rust_testcase(void) { run_case(index, 1); }         \
  void oslab_judge_lab_7_case_##slug##_testcase(void) {                                    \
    run_case(index, 0);                                                                    \
    run_case(index, 1);                                                                    \
  }
OSLAB_SCHEDULER_ENTRIES(ENTRY)
#undef ENTRY
void oslab_judge_lab_7_group_scheduler_testcase(void) {
  for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
    run_case(i, 0);
    run_case(i, 1);
  }
}

/* 本章入口仅运行当前实验，结束后返回调用处。 */
void oslab_judge_lab_7_testcase(void) { oslab_judge_lab_7_group_scheduler_testcase(); }
