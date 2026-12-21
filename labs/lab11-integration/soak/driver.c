/* 一个 shell 连续运行 8 轮，每轮的父任务向自己的队列收 256 条完成通知。 */
#include "../../support/course-resources/course-resources.h"
#include "../../support/judge/protocol.h"
#include "../common/capacity.h"
#include "../common/shell-checks.h"
#include "scenario.h"
#define ROUNDS 500000u
struct session {
  int32_t error, run, copy, join, status, unmount, clear, pressure, release;
  uint32_t reason;
  unsigned mode, held, owners[2], records[2], ids[2], destroyed[2], completed[2];
  uint64_t duplicate[2];
  int64_t final_pages, before_pages, after_pages, before_queues, after_queues, before_tasks,
      after_tasks;
  struct shell_result shell;
};
static const char *ids[] = {"soak.exhaustion-rollback-and-recovery", "soak.repeated-c",
                            "soak.repeated-rust", "soak.missing-entry-recovery",
                            "soak.same-run-resource-baseline"};
static unsigned length(const char *s) {
  unsigned n = 0;
  while (s[n])
    n++;
  return n;
}
/* shell 还在等键盘。用 run 会一直等下去，逐一 join 这些小任务即可。 */
static int64_t task_capacity(const uint8_t *elf, uint64_t bytes) {
  /* 每个程序至少占一页。这里只据此估计数组上限，实际可创建数由内核决定。 */
  uint64_t *tasks = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES * sizeof(*tasks), 16);
  if (!tasks)
    return -12;
  unsigned count = 0;
  int32_t rc = 0;
  int bad = 0;
  while (count < OSLAB_JUDGE_POOL_PAGES) {
    uint64_t id = 123;
    rc = oslab_task_create(elf, bytes, &id);
    if (rc) {
      if (id)
        bad = 1;
      break;
    }
    if (!id)
      bad = 1;
    for (unsigned i = 0; i < count; i++)
      if (tasks[i] == id)
        bad = 1;
    tasks[count++] = id;
  }
  int limit = count == OSLAB_JUDGE_POOL_PAGES;
  for (unsigned i = 0; i < count; i++) {
    int32_t status = -99;
    uint32_t reason = 99;
    if (oslab_task_join(tasks[i], &status, &reason) || status || reason != 1)
      bad = 1;
  }
  oslab_heap_free(tasks);
  if (bad)
    return -5;
  if (limit)
    return -75;
  return rc == -11 || rc == -12 ? (int64_t)count : rc;
}
static int read_shell(void *space, struct session *s) {
  s->copy = (int32_t)oslab_space_copy_in(space, &s->shell, SHELL_RESULT_VA, sizeof s->shell);
  if (s->copy != (int32_t)sizeof s->shell)
    return 0;
  if (s->shell.count > SHELL_EVENTS) {
    s->error = -75;
    return 0;
  }
  return 1;
}

/* 父任务交出 CPU 前把已核对的任务号保存在第 8 个字之后。
 * history 跨轮保留，不能把四轮中重复使用的同一批号算作 1024 个任务号。 */
static void save_owner(struct session *s, unsigned lang, unsigned run, const uint64_t *w,
                       uint64_t *history) {
  if (s->owners[lang] >= 4) {
    s->error = -75;
    return;
  }
  s->owners[lang]++;
  if (w[0] != UINT64_C(0x4f534c534f414b31) || w[1] != 1 || w[2] != lang || w[3] != run ||
      w[4] != 1 || w[5] > SOAK_CYCLES || w[6] != 1)
    return;
  s->records[lang] += (unsigned)w[5];
  s->destroyed[lang] += w[7] == 0;
  for (unsigned i = 0; i < w[5]; i++) {
    uint64_t id = w[8 + i];
    if (!id || id > INT64_MAX)
      continue;
    unsigned used = s->ids[0] + s->ids[1];
    unsigned pos = 0;
    while (pos < used && history[pos] != id)
      ++pos;
    if (pos < used) {
      if (!s->duplicate[lang])
        s->duplicate[lang] = id;
    } else {
      history[used] = id;
      s->ids[lang]++;
    }
  }
}

static struct session collect(unsigned mode) {
  struct session s = {0};
  s.mode = mode;
  void *warm = 0, *space = 0, *owner_space = 0;
  uint64_t task = 0, current_owner = 0;
  uint8_t *image = 0, *probe = 0;
  uint64_t *held = 0, *history = 0;
  int mounted = 0, window = 0;
  unsigned held_count = 0;
  unsigned first = mode == 3 ? 1 : 0, last = mode == 2 ? 0 : 1,
           expected_owners = (last - first + 1) * 4;
  unsigned used = 0, current_lang = 0, current_run = 0, terminated = 0;
  int owner_live = 0;
  uint64_t words[8 + SOAK_CYCLES] = {0};
  if ((s.error = oslab_space_create(&warm)))
    goto done;
  if ((s.error = oslab_space_destroy(warm)))
    goto done;
  warm = 0;
  image = oslab_heap_alloc(IMAGE_BYTES, 16);
  probe = oslab_heap_alloc(131072, 16);
  held = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES * sizeof *held, 16);
  history = oslab_heap_alloc(8 * SOAK_CYCLES * sizeof *history, 16);
  if (!image || !probe || !held || !history) {
    s.error = -12;
    goto done;
  }
  if (oslab_course_input_copy("lab11-integration/soak/inputs/ramdisk.img", image,
                              IMAGE_BYTES) != IMAGE_BYTES) {
    s.error = -2;
    goto done;
  }
  int64_t probe_bytes = oslab_course_input_copy(
      "lab11-integration/soak/inputs/capacity/capacity.elf", probe, 131072);
  if (probe_bytes <= 0) {
    s.error = -2;
    goto done;
  }
  if ((s.error = oslab_minifs_mount(image, IMAGE_BYTES)))
    goto done;
  mounted = 1;
  const uint8_t *elf = 0;
  uint64_t bytes = 0;
  if ((s.error = oslab_minifs_lookup((const uint8_t *)"shell", 5, &elf, &bytes)))
    goto done;
  const struct oslab_argument arg = {(const uint8_t *)"shell", 5};
  if ((s.error = oslab_task_create_args(elf, bytes, 1, &arg, &task)))
    goto done;
  if ((s.error = oslab_task_address_space(task, &space)))
    goto done;
  if ((s.error = oslab_task_set_stdin_owner(task)))
    goto done;
  /* 返回一次既可能是交出 CPU，也可能是时间片用完。等到 shell 真正开始
   * 读第一条命令，前后两次测量才都包括它创建的那一个队列。 */
  for (unsigned n = 0; n < 10000 && !s.shell.read_started && !s.shell.completed; n++) {
    s.run = oslab_task_run_once();
    if (s.run || !read_shell(space, &s))
      goto done;
  }
  if (!s.shell.entered || !s.shell.read_started || s.shell.completed) {
    s.error = -5;
    goto done;
  }
  oslab_judge_text("\n[长测] shell 已开始读命令。先数可用的任务槽、物理页和队列。\n");
  s.before_tasks = task_capacity(probe, (uint64_t)probe_bytes);
  s.before_pages = page_capacity();
  s.before_queues = queue_capacity();
  if (mode == 0 || mode == 1) {
    oslab_judge_text("[长测] 取走剩余的物理页。等第一次 spawn 返回 -12 就归还。\n");
    while (held_count < OSLAB_JUDGE_POOL_PAGES) {
      uint64_t pa = 0;
      s.pressure = oslab_page_alloc(&pa);
      if (s.pressure)
        break;
      held[held_count++] = pa;
    }
    s.held = held_count;
  }
  /* 第一个提示符已经输出。后面的命令逐一等提示符再发。 */
  oslab_judge_text(expected_owners == 8
                       ? "[长测] C、Rust 各跑四轮。每轮检查 256 个子任务的退出通知。\n"
                       : "[长测] 共四轮。每轮检查 256 个子任务的退出通知。\n");
  const uint8_t prompt[] = "oslab> ";
  const char *first_command = (mode == 0 || mode == 1) ? "rm soak-missing\n"
                              : first                  ? "soak-r 0\n"
                                                       : "soak-c 0\n";
  oslab_judge_input_uart((const uint8_t *)first_command, length(first_command));
  for (unsigned lang = first; lang <= last; lang++)
    for (unsigned run = 0; run < 4; run++) {
      if (!(mode == 0 || mode == 1) && lang == first && run == 0)
        continue;
      uint8_t command[] = "soak-c 0\n";
      command[5] = lang ? 'r' : 'c';
      command[7] = '0' + run;
      oslab_judge_input_uart_after(prompt, 7, command, 9);
    }
  if (mode == 0 || mode == 4) {
    oslab_judge_observe_begin("soak", "default");
    window = 1;
  }
  for (unsigned round = 0; round < ROUNDS; round++) {
    s.run = oslab_task_run_once();
    if (s.run || !read_shell(space, &s))
      goto done;
    while (used < s.shell.count && used < SHELL_EVENTS) {
      const struct shell_event *e = &s.shell.events[used++];
      if (e->kind == 1 && (shell_started(e, "soak-c") || shell_started(e, "soak-r")) &&
          e->returned <= 0) {
        /* 失败的 spawn 没有对应的完成消息。继续输入，保留后面的恢复结果。 */
        terminated++;
        if (!s.error)
          s.error = e->returned ? (int32_t)e->returned : -5;
      } else if (e->kind == 1 && (shell_started(e, "soak-c") || shell_started(e, "soak-r"))) {
        current_owner = (uint64_t)e->returned;
        current_lang = shell_started(e, "soak-r");
        current_run = s.owners[current_lang];
        owner_live = 1;
      }
      if (e->kind == 2 && used >= 2) {
        const struct shell_event *spawn = &s.shell.events[used - 2];
        if (shell_started(spawn, "soak-c") || shell_started(spawn, "soak-r")) {
          terminated++;
          s.completed[shell_started(spawn, "soak-r")] +=
              shell_received(e, spawn->returned, 0, 1);
        }
      }
    }
    /* 上一轮之后，父任务可能已经退出。每次调度回来都重新借用。 */
    if (owner_live && oslab_task_address_space(current_owner, &owner_space))
      owner_live = 0;
    if (owner_live) {
      if (oslab_space_copy_in(owner_space, words, owner_va[current_lang], sizeof words) !=
          (int64_t)sizeof words) {
        s.error = -5;
        goto done;
      }
      if (words[6]) {
        save_owner(&s, current_lang, current_run, words, history);
        owner_live = 0;
      }
    }
    if (s.shell.count && held_count) {
      while (held_count) {
        int32_t rc = oslab_page_free(held[--held_count]);
        if (rc)
          s.release = rc;
      }
    }
    if (terminated == expected_owners)
      break;
    if (s.shell.completed) {
      s.error = -5;
      goto done;
    }
    if (round == ROUNDS - 1) {
      s.error = -5;
      goto done;
    }
  }
  if (window)
    oslab_judge_output_end();
  window = 0;
  oslab_judge_text("\n[长测] 保留同一个 shell，复测可用的任务槽、物理页和队列。\n");
  s.after_tasks = task_capacity(probe, (uint64_t)probe_bytes);
  s.after_pages = page_capacity();
  s.after_queues = queue_capacity();
  oslab_judge_text("\n[长测] 先试一个不存在的命令，再用 cat 读一个不存在的文件。\n");
  oslab_judge_input_uart((const uint8_t *)"soak-absent\n", 12);
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)"cat soak-absent-file\n", 21);
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)"exit\n", 5);
  if (mode == 0 || mode == 4) {
    oslab_judge_observe_begin("soak", "default");
    window = 1;
  }
  for (unsigned n = 0; n < 10000 && !s.shell.completed; n++) {
    s.run = oslab_task_run_once();
    if (s.run || !read_shell(space, &s))
      goto done;
  }
  if (!s.shell.completed)
    s.error = -5;
done:
  if (window)
    oslab_judge_output_end();
  while (held_count) {
    int32_t rc = oslab_page_free(held[--held_count]);
    if (rc)
      s.release = rc;
  }
  /* 出错时 shell 可能仍在 read。先解除输入归属，避免 join 一直等它。 */
  s.clear = oslab_task_set_stdin_owner(0);
  if (task)
    s.join = oslab_task_join(task, &s.status, &s.reason);
  if (mounted)
    s.unmount = oslab_minifs_unmount();
  if (warm)
    oslab_space_destroy(warm);
  oslab_heap_free(image);
  oslab_heap_free(probe);
  oslab_heap_free(held);
  oslab_heap_free(history);
  s.final_pages = page_capacity();
  return s;
}
static void compare(const char *id, int64_t expected, int64_t actual) {
  oslab_judge_check_i64(id, oslab_judge_label(id), expected, actual);
}

static void check(const char *id, int64_t actual) {
  compare(id, oslab_judge_expected(id), actual);
}

static void evaluate(unsigned index, const struct session *s) {
  /* 提示符不带换行。下一条判定记录另起一行。 */
  oslab_judge_text("\n");
  check("session.error", s->error);
  check("session.run", s->run);
  compare("shell.copy", sizeof s->shell, s->copy);
  check("shell.completed", s->shell.completed);
  check("shell.join", s->join);
  if (!s->join && s->shell.completed) {
    check("shell.status", s->status);
    check("shell.reason", s->reason);
  }
  check("stdin.clear", s->clear);
  check("fs.unmount", s->unmount);
  check("cleanup.pages", s->final_pages);
  unsigned count =
      (s->mode == 2 || s->mode == 3 ? 4 : 8) * 2 + 3 + (s->mode == 0 || s->mode == 1);
  compare("events.count", count, s->shell.count);
  int same = s->shell.events[0].queue > 0;
  for (unsigned i = 1; i < s->shell.count && i < SHELL_EVENTS; i++)
    if (s->shell.events[i].queue != s->shell.events[0].queue)
      same = 0;
  check("queue.same", same);
  if (index == 1 || index == 5) {
    check("children.duplicate", s->duplicate[0] ? s->duplicate[0] : s->duplicate[1]);
    check("children.ids", s->ids[0] + s->ids[1]);
  }
  if (index == 1) {
    check("pressure.exhausted", s->pressure);
    check("pressure.held", s->held > 0);
    check("pressure.release", s->release);
    check("pressure.spawn", s->shell.events[0].returned);
    check("owners.runs", s->owners[0] + s->owners[1]);
    check("children.records", s->records[0] + s->records[1]);
    check("owners.completed", s->completed[0] + s->completed[1]);
    check("owners.queues", s->destroyed[0] + s->destroyed[1]);
  }
  if (index == 2 || index == 3) {
    unsigned lang = index - 2;
    check("owners.runs", s->owners[lang]);
    check("children.records", s->records[lang]);
    check("children.duplicate", s->duplicate[lang]);
    check("children.ids", s->ids[lang]);
    check("owners.queues", s->destroyed[lang]);
    check("owners.completed", s->completed[lang]);
  }
  if (index == 4) {
    unsigned n = s->shell.count <= SHELL_EVENTS ? s->shell.count : 0;
    const struct shell_event *e = n >= 3 ? &s->shell.events[n - 3] : &s->shell.events[0];
    check("missing.spawn", e->returned);
    check("missing.name", shell_started(e, "soak-absent"));
    check("followup.spawn", n >= 3 && shell_started(e + 1, "cat") && (e + 1)->returned > 0);
    check("followup.completion", n >= 3 && shell_received(e + 2, (e + 1)->returned, 1, 1));
  }
  if (index == 5) {
    /* shell 占多少页、内核有多少任务槽由实现决定。只比较同一次运行。 */
    compare("baseline.pages", s->before_pages, s->after_pages);
    compare("baseline.queues", s->before_queues, s->after_queues);
    compare("baseline.tasks", s->before_tasks, s->after_tasks);
    check("baseline.valid", s->before_pages > 0 && s->before_queues > 0 && s->before_tasks > 0);
    check("owners.completed", s->completed[0] + s->completed[1]);
    check("children.records", s->records[0] + s->records[1]);
  }
  if (s->error == -38 || s->run == -38 || s->copy == -38 || s->join == -38 ||
      s->unmount == -38 || s->clear == -38 || s->before_tasks == -38 || s->after_tasks == -38)
    oslab_judge_case_incomplete("UNIMPLEMENTED", "用到的空间、任务或文件接口返回了 -38");
  else if (index == 5 && (s->before_tasks == -75 || s->after_tasks == -75))
    oslab_judge_case_incomplete("PREREQUISITE",
                                "创建的任务数已经等于普通页总数，仍然没有收到资源耗尽错误");
  else
    oslab_judge_case_end();
}
static void begin(unsigned index) {
  oslab_judge_case_begin(11, "soak", ids[index - 1], 0, "default", "main");
}
static void run_case(unsigned index) {
  begin(index);
  struct session s = collect(index);
  evaluate(index, &s);
}
void oslab_judge_lab_11_group_soak_testcase(void) {
  /* 第四项核对长测和随后的恢复过程。五项共用一次运行。 */
  begin(4);
  struct session s = collect(0);
  evaluate(4, &s);
  for (unsigned index = 1; index <= 5; index++) {
    if (index == 4)
      continue;
    begin(index);
    evaluate(index, &s);
  }
}
void oslab_judge_lab_11_case_soak_exhaustion_rollback_and_recovery_testcase(void) {
  run_case(1);
}
void oslab_judge_lab_11_case_soak_repeated_c_testcase(void) { run_case(2); }
void oslab_judge_lab_11_case_soak_repeated_rust_testcase(void) { run_case(3); }
void oslab_judge_lab_11_case_soak_missing_entry_recovery_testcase(void) { run_case(4); }
void oslab_judge_lab_11_case_soak_same_run_resource_baseline_testcase(void) { run_case(5); }
