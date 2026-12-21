/* 宿主上运行课程 shell。管道模拟串口，下面的几个命令模拟子任务。 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include "oslab/mq.h"
#include "oslab/spawn.h"
#include "oslab/syscall.h"

int64_t oslab_sys_read(int32_t fd, void *buffer, uint64_t count) {
  return read(fd, buffer, (size_t)count);
}

int64_t oslab_sys_write(int32_t fd, const void *buffer, uint64_t count) {
  const char *mode = getenv("OSLAB_TEST_WRITE");
  if (mode) {
    if (strcmp(mode, "too-much") == 0) return (int64_t)count + 1;
    if (strcmp(mode, "zero") == 0) return 0;
    if (strcmp(mode, "short") == 0 && count > 2) count = 2;
  }
  return write(fd, buffer, (size_t)count);
}

int64_t oslab_sys_mq_create(void) { return 1; }

static struct oslab_mq_record completion;

int64_t oslab_sys_mq_recv(uint64_t queue, struct oslab_mq_record *record) {
  if (queue != 1 || !completion.kind) return -OSLAB_EINVAL;
  *record = completion;
  completion.kind = 0;
  return 0;
}

static int named(const char *name, uint64_t length, const char *wanted) {
  return strlen(wanted) == length && memcmp(name, wanted, length) == 0;
}

int64_t oslab_sys_spawn(const char *name, uint64_t length,
                       const struct oslab_spawn_arg *arguments,
                       uint64_t argc, uint64_t queue) {
  if (queue != 1) return -OSLAB_EINVAL;
  fprintf(stderr, "%.*s", (int)length, name);
  for (uint64_t i = 0; i + 1 < argc; ++i)
    fprintf(stderr, " %.*s", (int)arguments[i].length,
            (const char *)(uintptr_t)arguments[i].bytes);
  fputc('\n', stderr);
  fflush(stderr);
  if (named(name, length, "badelf")) return -OSLAB_ENOEXEC;
  if (named(name, length, "no-pages")) return -OSLAB_ENOMEM;
  if (named(name, length, "stub")) return -OSLAB_ENOSYS;
  if (named(name, length, "unexpected")) return INT64_MIN;
  if (named(name, length, "zero-id")) return 0;

  completion = (struct oslab_mq_record){
      .kind = OSLAB_MQ_RECORD_KIND_TASK_COMPLETION,
      .source_task_id = 17,
      .completion_status = 255,
      .completion_reason = OSLAB_MQ_COMPLETION_REASON_NORMAL_EXIT,
  };
  if (named(name, length, "trap") || named(name, length, "trap-zero")) {
    completion.completion_reason = OSLAB_MQ_COMPLETION_REASON_TASK_TRAP;
    completion.completion_status = named(name, length, "trap") ? -1 : 0;
  } else if (named(name, length, "too-high")) {
    completion.completion_status = 256;
  } else if (named(name, length, "negative")) {
    completion.completion_status = -1;
  } else if (named(name, length, "other-child")) {
    completion.source_task_id = 18;
  } else if (!named(name, length, "ok")) {
    completion.kind = 0;
    return -OSLAB_ENOENT;
  }
  return 17;
}
