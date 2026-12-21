/* 只在 run_once 返回后读写两个程序各自的 probe。 */
#include "../common/shell-session.h"
#include "probe.h"
#include "scenario.h"
#include <stddef.h>

struct observation {
  uint64_t first, last, stage;
  int64_t read_error, start, stop;
  int isolated, stop_sent;
};

static int sample(struct observation *obs, uint64_t task, void **space,
                  struct concurrent_probe *data) {
  int64_t rc = oslab_task_address_space(task, space);
  if (!rc) {
    rc = oslab_space_copy_in(*space, data, PROBE_VA, sizeof *data);
    if (rc == sizeof *data)
      return 1;
  }
  obs->read_error = rc ? rc : -5;
  return 0;
}

static int64_t signal(void *space, uint64_t command) {
  return oslab_space_copy_out(space, PROBE_VA + offsetof(struct concurrent_probe, command),
                              &command, sizeof command);
}

static void observe(struct observation *obs, uint64_t parent_id) {
  /* spawn 创建的任务退出就可能被回收。本回合借到的句柄不带到下一回合。 */
  if (obs->stop_sent || obs->read_error)
    return;
  void *parent_space = 0, *child_space = 0;
  struct concurrent_probe parent, child;
  if (!sample(obs, parent_id, &parent_space, &parent) || !parent.child || !parent.counter)
    return;
  if (!sample(obs, parent.child, &child_space, &child)) {
    /* 子任务已经意外退出时，父任务不用再空转。读取失败本身会单独报错。 */
    obs->stop_sent = 1;
    obs->stop = signal(parent_space, STOP_COUNTING);
    return;
  }
  obs->last = parent.counter;
  obs->stage = child.stage;
  if (!obs->first) {
    obs->first = parent.counter;
    obs->isolated = parent.tag == PROBE_INITIAL && child.tag == PROBE_INITIAL &&
                    !parent.command && !child.command && !child.stage;
    obs->start = signal(child_space, START_ACTOR);
    return;
  }
  /* 同一个 hart 上，两边必然在不同的调度回合前进。与首次采样比较。 */
  if (child.stage >= 2 && parent.counter > obs->first) {
    obs->isolated &= parent.tag == PROBE_INITIAL && !parent.command &&
                     child.tag == PROBE_ACTOR && child.command == START_ACTOR;
    obs->stop_sent = 1;
    obs->stop = signal(parent_space, STOP_COUNTING);
  }
}

static void run_shell(void *space, struct shell_result *result) {
  const uint8_t prompt[] = "oslab> ";
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)"concurrent-run\n", 15);
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)"exit\n", 5);
  oslab_judge_observe_begin("concurrency", "default");
  struct observation obs = {0};
  int32_t ran = 0;
  int64_t copied = 0;
  for (unsigned n = 0; !result->completed && n < 50000; ++n) {
    ran = oslab_task_run_once();
    if (ran)
      break;
    copied = oslab_space_copy_in(space, result, SHELL_RESULT_VA, sizeof *result);
    if (copied != sizeof *result)
      break;
    if (result->count && result->events[0].returned > 0)
      observe(&obs, result->events[0].returned);
  }
  oslab_judge_output_end();

  check("shell.run", ran);
  compare("shell.copy", sizeof *result, copied);
  check("shell.completed", result->completed);
  check("shell.return", result->status);
  compare("events.count", 2, result->count);
  const struct shell_event *spawn = &result->events[0], *receive = &result->events[1];
  check("parent.spawn", shell_started(spawn, "concurrent-run") && spawn->returned > 0);
  oslab_judge_fact("C_first", obs.first);
  oslab_judge_fact("C_last", obs.last);
  oslab_judge_fact("Rust_lines", obs.stage);
  check("probe.read", obs.read_error);
  check("compute.observed", obs.first > 0);
  check("actor.start", obs.start);
  check("compute.preempted", obs.first && obs.last > obs.first && obs.stage >= 2);
  check("space.isolated", obs.isolated && obs.stage >= 2);
  check("compute.stop", obs.stop);
  check("parent.completion", shell_received(receive, spawn->returned, 0, 1));
  check("queue.same", spawn->queue > 0 && spawn->queue == receive->queue);
}

void oslab_judge_lab_11_case_scheduler_concurrent_isolation_testcase(void) {
  oslab_judge_case_begin(11, "concurrency", "scheduler.concurrent-isolation", 0, "default",
                         "main");
  oslab_judge_text("[并发] C 一直计数。Rust 第一次睡醒后改写 0x40000，打印 ACTOR_1。"
                   "这时 C 的计数应当增加，0x40000 里的值应当没变。\n");
  struct shell_session session = {0};
  if (start_shell(&session, "lab11-integration/concurrency/inputs/ramdisk.img", IMAGE_BYTES,
                  1)) {
    /* 与实验七一样，在此期间允许 U 态读 time，返回前恢复。 */
    uint64_t previous;
    __asm__ volatile("csrrs %0,scounteren,%1" : "=r"(previous) : "r"(UINT64_C(2)) : "memory");
    run_shell(session.space, session.result);
    __asm__ volatile("csrw scounteren,%0" : : "r"(previous) : "memory");
  }
  finish_shell(&session);
}

void oslab_judge_lab_11_group_concurrency_testcase(void) {
  oslab_judge_lab_11_case_scheduler_concurrent_isolation_testcase();
}
