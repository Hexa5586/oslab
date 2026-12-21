/* 并发、文件和错误恢复各用一份可写的磁盘。长测在 shell 运行时另测容量。 */
#ifndef COURSE_SHELL_SESSION_H
#define COURSE_SHELL_SESSION_H

#include "../../support/course-resources/course-resources.h"
#include "capacity.h"
#include "shell-checks.h"

struct shell_session {
  uint8_t *image;
  struct shell_result *result;
  uint64_t task;
  void *space;
  int mounted;
  int64_t pages, queues;
};

static int unavailable;

static int compare(const char *id, int64_t want, int64_t got) {
  if (got == -38)
    unavailable = 1;
  return oslab_judge_check_i64(id, oslab_judge_label(id), want, got);
}

static int check(const char *id, int64_t got) {
  return compare(id, oslab_judge_expected(id), got);
}

/* 有些实现到首次建地址空间时才分配共享的内核页表。先建再销毁，前后
 * 可用页数才可比。with_log 为零时直接运行课程磁盘中的普通 shell。 */
static int start_shell(struct shell_session *s, const char *input, uint64_t size,
                       int with_log) {
  unavailable = 0;
  void *warm = 0;
  if (!check("warm.create", oslab_space_create(&warm)) ||
      !check("warm.destroy", oslab_space_destroy(warm)))
    return 0;
  s->pages = page_capacity();
  s->queues = queue_capacity();
  if (!check("pages.positive", s->pages > 0) || !check("queues.available", s->queues))
    return 0;
  s->image = oslab_heap_alloc(size, 16);
  if (with_log)
    s->result = oslab_heap_alloc(sizeof *s->result, 16);
  if (!check("fixture.buffer", s->image && (!with_log || s->result)))
    return 0;
  if (s->result)
    memset(s->result, 0, sizeof *s->result);
  if (!compare("fixture.input", size, oslab_course_input_copy(input, s->image, size)) ||
      !check("fs.mount", oslab_minifs_mount(s->image, size)))
    return 0;
  s->mounted = 1;
  const uint8_t *elf = 0;
  uint64_t bytes = 0;
  const struct oslab_argument arg = {(const uint8_t *)"shell", 5};
  if (!check("shell.lookup", oslab_minifs_lookup(arg.bytes, arg.length, &elf, &bytes)) ||
      !check("shell.create", oslab_task_create_args(elf, bytes, 1, &arg, &s->task)))
    return 0;
  if (with_log && !check("shell.space", oslab_task_address_space(s->task, &s->space)))
    return 0;
  return check("stdin.owner", oslab_task_set_stdin_owner(s->task));
}

static void finish_shell(struct shell_session *s) {
  /* 如果读命令时出错，解除输入归属可让阻塞的 read 返回，join 才能结束。 */
  check("stdin.release", oslab_task_set_stdin_owner(0));
  int32_t status = -1;
  uint32_t reason = 0;
  if (s->task && check("shell.join", oslab_task_join(s->task, &status, &reason))) {
    check("shell.status", status);
    check("shell.reason", reason);
  }
  if (s->mounted)
    check("fs.unmount", oslab_minifs_unmount());
  oslab_heap_free(s->result);
  oslab_heap_free(s->image);
  if (s->pages > 0)
    compare("pages.restored", s->pages, page_capacity());
  if (s->queues > 0)
    compare("queues.restored", s->queues, queue_capacity());
  if (unavailable)
    oslab_judge_case_incomplete("UNIMPLEMENTED", "所调用的接口返回了 -38");
  else
    oslab_judge_case_end();
}

#endif
