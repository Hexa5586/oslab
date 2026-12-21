/* 结果放在本程序的数据页里。内核调用者在两次调度之间读写这页。 */
#include "oslab/syscall.h"
#include <stdint.h>

struct sched_result {
  uint64_t entered, progress, phase, done, cookie, before_ticks, after_ticks, read_return,
      byte, command, tail_error;
};
__attribute__((section(
    ".data.course_result"))) volatile struct sched_result oslab_scheduler_course_result = {
    .cookie = SCHED_COOKIE};
#define result oslab_scheduler_course_result
extern void oslab_workload_anchor(void);

#if defined(SCHED_INPUT_PEER) || defined(SCHED_SLEEP_PEER)
static int wait_for(uint64_t command) {
  while (result.command < command)
    if (oslab_sys_yield() != 0)
      return 0;
  return 1;
}
#endif
#if defined(SCHED_SLEEP) || defined(SCHED_SLEEP_PEER)
static uint64_t ticks(void) {
  uint64_t value;
  __asm__ volatile("rdtime %0" : "=r"(value));
  return value;
}
#endif

#ifdef SCHED_EXIT
/* _start 在改动栈指针前传入 sp。两份程序各有一个角色字母。 */
static int same(const char *s, const char *expected) {
  if (!s)
    return 0;
  while (*expected && *s == *expected) {
    ++s;
    ++expected;
  }
  return *s == *expected;
}

static uint64_t check_args(uint64_t argc, const char *const *argv, uintptr_t sp) {
  if ((sp & 15) || argc != 4 || *(const uint64_t *)sp != argc || (uintptr_t)argv != sp + 8)
    return 1;
  if (argv[4] || argv[5])
    return 2;
  if (!same(argv[0], "exit") || !same(argv[1], "中"))
    return 3;
  if (!same(argv[2], SCHED_COOKIE == 17 ? "A" : "B") || !same(argv[3], ""))
    return 4;
  return 0;
}
#endif

__attribute__((noreturn)) void oslab_user_main(uint64_t argc, const char *const *argv,
                                               uintptr_t sp) {
#ifndef SCHED_EXIT
  (void)argc;
  (void)argv;
  (void)sp;
#endif
  oslab_workload_anchor();
  result.entered = 1;
#if defined(SCHED_COUNTER)
  /* 这里没有系统调用。调度器要能打断两位计数者。 */
  while (!result.command)
    result.progress += 1;
  int good = result.progress > 0;
#elif defined(SCHED_SLEEP)
  static const struct oslab_sys_timespec delay = {0, 200000000};
  result.before_ticks = ticks();
  result.phase = 1;
  int64_t rc = oslab_sys_sleep(&delay, 0);
  result.after_ticks = ticks();
  result.read_return = (uint64_t)rc;
  result.phase = 2;
  int good = rc == 0;
#elif defined(SCHED_INPUT)
  unsigned char data[4] = {0, 0xa5, 0xa5, 0xa5};
  result.phase = 1;
  int64_t rc = oslab_sys_read(0, data, sizeof data);
  result.read_return = (uint64_t)rc;
  result.byte = data[0];
  for (unsigned i = 1; i < 4; ++i)
    if (data[i] != 0xa5) {
      result.tail_error = i;
      break;
    }
  result.phase = 2;
  int good = rc == 1 && data[0] == 'q' && result.tail_error == 0;
#elif defined(SCHED_INPUT_PEER) || defined(SCHED_SLEEP_PEER)
  /* A 宣布要等待后再开算。此前取得的时间片不计入进度。 */
  int good = wait_for(1);
  result.progress += 1;
#ifdef SCHED_SLEEP_PEER
  /* B 第一次加一后立刻读钟。内核来取结果时，可能已经过去很久了。 */
  result.after_ticks = ticks();
#endif
  for (unsigned i = 1; i < SCHED_TOTAL; ++i)
    result.progress += 1;
  good &= result.progress == SCHED_TOTAL;
#elif defined(SCHED_EXIT)
  result.phase = check_args(argc, argv, sp);
  int good = result.phase == 0;
#else
#error 未登记的调度程序
#endif
  result.done = 1;
#ifdef SCHED_INPUT_PEER
  /* 让调用者有机会读完计算结果，再用 join 运行到退出。 */
  good &= wait_for(2);
#endif
#ifdef SCHED_EXIT
  const int normal = SCHED_COOKIE == 17 ? -233 : 0x117;
#else
  const int normal = 0;
#endif
  oslab_sys_exit(good && result.cookie == SCHED_COOKIE ? normal : 7);
}
