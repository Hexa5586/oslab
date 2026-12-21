/* 编译实验十一的用户程序时，链接器把 shell 的四个库调用转到这里。
 * __real_* 仍执行原来的系统调用。结果写在 shell 自己的数据段里。 */
#include "oslab/mq.h"
#include "oslab/spawn.h"
#include "oslab/syscall.h"
#include "shell-result.h"

volatile struct shell_result oslab_course_shell_result;
#define result oslab_course_shell_result
extern int oslab_shell_main(void);
extern int64_t __real_oslab_sys_mq_create(void);
extern int64_t __real_oslab_sys_read(int32_t, void *, uint64_t);
extern int64_t __real_oslab_sys_spawn(const char *, uint64_t, const struct oslab_spawn_arg *,
                                      uint64_t, uint64_t);
extern int64_t __real_oslab_sys_mq_recv(uint64_t, struct oslab_mq_record *);

/* 只写一次，免得时钟到点，子任务的第一行刚好插在函数名和返回值之间。 */
static void report(const char *prefix, int64_t value) {
  char line[96], digits[20];
  unsigned n = 0, count = 0;
  while (*prefix)
    line[n++] = *prefix++;
  if (value < 0)
    line[n++] = '-';
  uint64_t v = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
  do {
    digits[count++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  while (count)
    line[n++] = digits[--count];
  line[n++] = '\n';
  (void)oslab_sys_write(1, line, n);
}

int64_t __wrap_oslab_sys_mq_create(void) {
  int64_t rc = __real_oslab_sys_mq_create();
  if (rc > 0) {
    /* shell 已经建好队列，还没打印第一个提示符。这时才可以取走空闲页。 */
    result.entered = 1;
    oslab_sys_yield();
  }
  return rc;
}

int64_t __wrap_oslab_sys_read(int32_t fd, void *buffer, uint64_t length) {
  if (fd == 0 && length)
    result.read_started = 1;
  return __real_oslab_sys_read(fd, buffer, length);
}

static volatile struct shell_event *next(void) {
  uint64_t n = result.count;
  return n < SHELL_EVENTS ? &result.events[n] : 0;
}

int64_t __wrap_oslab_sys_spawn(const char *name, uint64_t length,
                              const struct oslab_spawn_arg *argv, uint64_t argc,
                              uint64_t queue) {
  int64_t rc = __real_oslab_sys_spawn(name, length, argv, argc, queue);
  volatile struct shell_event *event = next();
  if (event) {
    event->kind = 1;
    event->returned = rc;
    event->queue = queue;
    event->name_length = length;
    for (unsigned i = 0; i < length && i < sizeof event->name; i++)
      event->name[i] = name[i];
    result.count++;
  }
  report("[shell场景] spawn返回：", rc);
  /* 若刚刚遇到 -ENOMEM，S 态在这里把持有的页还给分配器。 */
  oslab_sys_yield();
  return rc;
}

int64_t __wrap_oslab_sys_mq_recv(uint64_t queue, struct oslab_mq_record *message) {
  int64_t rc = __real_oslab_sys_mq_recv(queue, message);
  volatile struct shell_event *event = next();
  if (event) {
    event->kind = 2;
    event->returned = rc;
    event->queue = queue;
    if (rc == 0)
      for (unsigned i = 0; i < sizeof event->message; i++)
        event->message[i] = ((unsigned char *)message)[i];
    result.count++;
  }
  report("[shell场景] mq_recv返回：", rc);
  oslab_sys_yield();
  return rc;
}

int main(void) {
  int rc = oslab_shell_main();
  result.status = rc;
  result.completed = 1;
  return rc;
}
