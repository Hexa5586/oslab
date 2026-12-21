/* 第一条命令失败后，检查同一个 shell 能否启动 cat 并收取退出通知。 */
#include "../common/shell-session.h"
#include "scenario.h"

static uint64_t length(const char *s) {
  uint64_t n = 0;
  while (s[n])
    n++;
  return n;
}
static void run_case(unsigned index) {
  const struct recovery_case *c = &recovery_cases[index];
  struct shell_session session = {0};
  uint64_t *held = 0;
  unsigned held_count = 0;
  oslab_judge_case_begin(11, "shell-recovery", c->id, c->name, "default", "main");
  oslab_judge_text("[错误恢复] 先运行 ");
  oslab_judge_text(c->program);
  oslab_judge_text("。回到提示符后再运行 cat recovery-missing。\n");
  if (!start_shell(&session, "lab11-integration/shell-recovery/inputs/ramdisk.img", IMAGE_BYTES,
                   1))
    goto cleanup;
  struct shell_result *result = session.result;
  void *space = session.space;
  int32_t ran = 0, copied = 0;
  unsigned rounds = 0;
  while (!result->entered && !result->completed && rounds++ < 10000) {
    ran = oslab_task_run_once();
    if (ran)
      break;
    copied = oslab_space_copy_in(space, result, SHELL_RESULT_VA, sizeof(*result));
    if (copied != (int64_t)sizeof(*result))
      break;
  }
  if (!check("shell.entered",
             result->entered == 1 && ran == 0 && copied == (int64_t)sizeof(*result)))
    goto cleanup;
  int32_t pressure = 0;
  if (index == 2) {
    held = oslab_heap_alloc(OSLAB_JUDGE_POOL_PAGES * sizeof *held, 16);
    if (!held) {
      check("pressure.held", 0);
      goto cleanup;
    }
    oslab_judge_text("[错误恢复] 先取走空闲页。等 rm 启动失败，立即把页还回去。\n");
    while (held_count < OSLAB_JUDGE_POOL_PAGES) {
      uint64_t pa = 0;
      pressure = oslab_page_alloc(&pa);
      if (pressure)
        break;
      held[held_count++] = pa;
    }
    if (!check("pressure.exhausted", pressure))
      goto cleanup;
    if (!check("pressure.held", held_count > 0))
      goto cleanup;
  }
  const uint8_t prompt[] = "oslab> ";
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)c->command, length(c->command));
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)"cat recovery-missing\n", 21);
  oslab_judge_input_uart_after(prompt, 7, (const uint8_t *)"exit\n", 5);
  oslab_judge_observe_begin("shell-recovery", "default");
  rounds = 0;
  int32_t release = 0;
  while (!result->completed && rounds++ < 20000) {
    ran = oslab_task_run_once();
    if (ran)
      break;
    copied = oslab_space_copy_in(space, result, SHELL_RESULT_VA, sizeof(*result));
    if (copied != (int64_t)sizeof(*result))
      break;
    if (result->count) {
      while (held_count) {
        int32_t rc = oslab_page_free(held[--held_count]);
        if (rc)
          release = rc;
      }
    }
  }
  oslab_judge_output_end();
  check("shell.run", ran);
  compare("shell.copy", sizeof(*result), copied);
  check("shell.completed", result->completed);
  check("shell.return", result->status);
  if (index == 2)
    check("pressure.release", release);
  const unsigned follow = index == 3 ? 2 : 1, completion = follow + 1;
  compare("events.count", index == 3 ? 4 : 3, result->count);
  check("first.spawn", c->result > 0
                           ? (result->events[0].returned > 0 ? 1 : result->events[0].returned)
                           : result->events[0].returned);
  check("first.program", shell_started(&result->events[0], c->program));
  if (index == 3)
    check("trap.completion",
          shell_received(&result->events[1], result->events[0].returned, -1, 2));
  check("followup.spawn",
        shell_started(&result->events[follow], "cat") && result->events[follow].returned > 0);
  check("followup.completion",
        shell_received(&result->events[completion], result->events[follow].returned, 1, 1));
  int same_queue = result->events[0].queue > 0;
  for (unsigned i = 1; i < result->count && i < SHELL_EVENTS; i++)
    if (result->events[i].queue != result->events[0].queue)
      same_queue = 0;
  check("queue.same", same_queue);
cleanup:
  while (held_count)
    oslab_page_free(held[--held_count]);
  oslab_heap_free(held);
  finish_shell(&session);
}
void oslab_judge_lab_11_case_shell_recovery_missing_file_testcase(void) { run_case(0); }
void oslab_judge_lab_11_case_shell_recovery_bad_elf_testcase(void) { run_case(1); }
void oslab_judge_lab_11_case_shell_recovery_memory_exhaustion_testcase(void) { run_case(2); }
void oslab_judge_lab_11_case_shell_recovery_task_trap_testcase(void) { run_case(3); }
void oslab_judge_lab_11_group_shell_recovery_testcase(void) {
  for (unsigned i = 0; i < 4; i++)
    run_case(i);
}
