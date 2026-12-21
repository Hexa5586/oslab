/* 用户态记录按返回顺序追加，S 态在两次调度之间读取。 */
#ifndef OSLAB_COURSE_SHELL_RESULT_H
#define OSLAB_COURSE_SHELL_RESULT_H
#include <stdint.h>
#define SHELL_EVENTS 32
struct shell_event {
  uint64_t kind; /* 1=spawn，2=mq_recv。按真实返回顺序追加。 */
  int64_t returned;
  uint64_t queue;
  uint64_t name_length;
  char name[32];
  unsigned char message[96];
};
struct shell_result {
  uint64_t entered, read_started, completed, count;
  int64_t status;
  struct shell_event events[SHELL_EVENTS];
};
#endif
