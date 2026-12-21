/* 用户程序自己的数据。调用者在创建后填入前三项，任务运行时只改 release。 */
#ifndef OSLAB_MQ_WORK_H
#define OSLAB_MQ_WORK_H
#include <stdint.h>

enum role {
  SEND_ONE = 1,
  READ_FOUR,
  WRAP,
  WAIT,
  SEND_TWO,
  POINTERS,
  OWNER,
  RESERVATION,
  CANCEL,
  CHILD
};

struct mq_work {
  uint64_t role, queue, arg;
  volatile uint64_t release, phase;
  int64_t result[64];
  struct oslab_mq_record received[21];
};

_Static_assert(sizeof(struct mq_work) == 2568, "C/Rust message data size");
#endif
