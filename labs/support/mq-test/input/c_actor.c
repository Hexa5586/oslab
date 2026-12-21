/* 实验八和实验十使用的无参程序。收发经过用户库，收到的字节留在自己的数据页。 */
#include "oslab/mq.h"
#include "oslab/syscall.h"
#include "work.h"
#include <stddef.h>

struct mq_work oslab_mq_work;
#define data oslab_mq_work
#define rc data.result

static int64_t send(uint64_t q, uint8_t tag) {
  struct oslab_mq_message m = {.payload_length = 1, .payload = {tag}};
  return oslab_sys_mq_send(q, &m);
}

static int64_t receive(uint64_t q, unsigned index) {
  return oslab_sys_mq_recv(q, &data.received[index]);
}

static void pause_at(uint64_t step) {
  data.phase = step;
  while (data.release < step)
    if (oslab_sys_yield() != 0)
      oslab_sys_exit(1);
}

/* 已有 15 条队列。这一条在装满后先取走五条，再补五条。 */
static void wrap(void) {
  rc[0] = oslab_sys_mq_create();
  if (rc[0] <= 0)
    return;
  uint64_t q = (uint64_t)rc[0];
  rc[1] = oslab_sys_mq_create();
  if (rc[1] > 0)
    (void)oslab_sys_mq_destroy((uint64_t)rc[1]);
  for (unsigned i = 0; i < 16; ++i)
    if ((rc[10 + i] = send(q, (uint8_t)i)) != 0)
      return;
  rc[2] = send(q, 16);
  rc[3] = oslab_sys_mq_send(q, NULL);
  struct oslab_mq_message m = {.requested_kind = 2};
  rc[4] = oslab_sys_mq_send(q, &m);
  m.requested_kind = 0;
  m.payload_length = 65;
  rc[5] = oslab_sys_mq_send(q, &m);
  m.payload_length = 1;
  m.payload[63] = 1;
  rc[6] = oslab_sys_mq_send(q, &m);

  for (unsigned i = 0; i < 5; ++i)
    if ((rc[32 + i] = receive(q, i)) != 0)
      return;
  for (unsigned i = 16; i < 21; ++i)
    if ((rc[10 + i] = send(q, (uint8_t)i)) != 0)
      return;
  rc[7] = send(q, 21);
  for (unsigned i = 5; i < 21; ++i)
    if ((rc[32 + i] = receive(q, i)) != 0)
      return;
  rc[8] = oslab_sys_mq_destroy(q);
  rc[9] = oslab_sys_mq_create();
  if (rc[9] > 0)
    rc[53] = oslab_sys_mq_destroy((uint64_t)rc[9]);
}

/* 栈顶的最后八字节属于本任务，下一页无映射。这里只直接访问这八字节。 */
static void pointers(uint64_t q) {
  const uintptr_t edge = UINT64_C(0x3ffffefff8);
  volatile uint64_t *prefix = (volatile uint64_t *)edge;
  *prefix = UINT64_C(1) << 32;
  rc[0] = oslab_sys_mq_send(q, NULL);
  rc[1] = oslab_sys_mq_send(q, (const struct oslab_mq_message *)UINTPTR_MAX);
  rc[2] = oslab_sys_mq_send(q, (const struct oslab_mq_message *)edge);
  rc[3] = send(q, 'A');
  rc[4] = send(q, 'B');
  if (rc[3] || rc[4])
    return;
  /* 尾部再放三个不同标记。即使三次拒绝都误取了消息，重试也有内容可读。 */
  for (unsigned i = 0; i < 3; ++i)
    if ((rc[10 + i] = send(q, (uint8_t)('C' + i))) != 0)
      return;
  *prefix = UINT64_C(0x5555555555555555);
  rc[5] = oslab_sys_mq_recv(q, (struct oslab_mq_record *)UINTPTR_MAX);
  rc[6] = oslab_sys_mq_recv(q, NULL);
  rc[7] = oslab_sys_mq_recv(q, (struct oslab_mq_record *)edge);
  rc[8] = *prefix == UINT64_C(0x5555555555555555);
  rc[13] = receive(q, 0);
  rc[14] = receive(q, 1);
}

/* 子任务仍活着时先查一次。它退出并被回收以后，再查一次。 */
static void completion(uint64_t q, int cancel) {
  if (cancel) {
    rc[0] = oslab_sys_mq_destroy(q);
    rc[1] = oslab_sys_mq_create();
    pause_at(1);
    rc[2] = receive(q, 0);
    if (rc[1] <= 0)
      return;
    uint64_t newer = (uint64_t)rc[1];
    for (unsigned i = 0; i < 16; ++i)
      if ((rc[10 + i] = send(newer, (uint8_t)i)) != 0)
        return;
    rc[3] = send(newer, 16);
    for (unsigned i = 0; i < 16; ++i)
      if ((rc[32 + i] = receive(newer, i + 1)) != 0)
        return;
    rc[4] = oslab_sys_mq_destroy(newer);
  } else {
    rc[0] = oslab_sys_mq_create();
    struct oslab_mq_message forged = {.requested_kind = 2};
    rc[1] = oslab_sys_mq_send((uint64_t)rc[0], &forged);
    rc[2] = oslab_sys_mq_destroy((uint64_t)rc[0]);
    rc[3] = send(q, 'A');
    rc[4] = oslab_sys_mq_send(q, NULL);
    rc[5] = oslab_sys_mq_recv(q, NULL);
    rc[6] = send(q, 'A');
    pause_at(1);
    rc[7] = oslab_sys_mq_recv(q, NULL);
    rc[8] = send(q, 'A');
    if (rc[8] != -OSLAB_EBUSY)
      return;
    rc[9] = receive(q, 0);
    rc[10] = send(q, 'A');
    if (!rc[10])
      rc[11] = receive(q, 1);
  }
}

__attribute__((noreturn)) void oslab_user_main(void) {
  uint64_t q = data.queue;
  switch (data.role) {
  case SEND_ONE:
    rc[0] = oslab_sys_mq_destroy(q);
    rc[1] = send(q, (uint8_t)data.arg);
    break;
  case READ_FOUR:
    for (unsigned i = 0; i < 4; ++i)
      if ((rc[i] = receive(q, i)) != 0)
        break;
    break;
  case WRAP:
    wrap();
    break;
  case WAIT:
    data.phase = 1;
    rc[0] = receive(q, 0);
    if (data.arg) {
      rc[1] = send(q, 'A');
      rc[2] = oslab_sys_mq_recv(q, NULL);
    }
    break;
  case SEND_TWO:
    rc[0] = send(q, 'A');
    rc[1] = send(q, 'B');
    break;
  case POINTERS:
    pointers(q);
    break;
  case OWNER:
    pause_at(1);
    break;
  case RESERVATION:
  case CANCEL:
    completion(q, data.role == CANCEL);
    break;
  case CHILD:
    pause_at(1);
    oslab_sys_exit(23);
  default:
    oslab_sys_exit(2);
  }
  data.phase = 2;
  oslab_sys_exit(0);
}
