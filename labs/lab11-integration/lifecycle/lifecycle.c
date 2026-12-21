/* 用户所有者只执行真实spawn/MQ/exit。课程S函数通过本程序自己的数据安排先后，
 * 不读取学生任务表，也不把调用前的标记当作已经退出或已经回收。 */
#include "oslab/mq.h"
#include "oslab/spawn.h"
#include "oslab/syscall.h"
#include "result.h"
#include <stdint.h>
volatile struct lifecycle_result oslab_lifecycle_result;
static void wait_round(void) {
  if (oslab_lifecycle_result.command == 7) {
    const struct oslab_sys_timespec delay = {0, 1000000};
    (void)oslab_sys_sleep(&delay, 0);
  } else {
    (void)oslab_sys_yield();
  }
}
static void pause_at(uint64_t phase, uint64_t command) {
  oslab_lifecycle_result.phase = phase;
  while (oslab_lifecycle_result.command != command) {
    if (oslab_lifecycle_result.command == 255)
      oslab_sys_exit(120);
    wait_round();
  }
  oslab_lifecycle_result.command = 0;
}
/* 删除后的phase3仍保留owner和child。命令5只安排一次真正read，
 * 命令6确认S端已读到返回结果，再回到原先等待DATA哨兵的phase3。
 * 这里的字段属于课程用户程序，不是要求内核暴露输入所有者。 */
static void pause_after_completion(void) {
  oslab_lifecycle_result.phase = 3;
  while (oslab_lifecycle_result.command != 3) {
    if (oslab_lifecycle_result.command == 255)
      oslab_sys_exit(120);
    if (oslab_lifecycle_result.command == 5) {
      uint8_t byte = 0xa5;
      oslab_lifecycle_result.input_return = -99;
      oslab_lifecycle_result.input_byte = byte;
      oslab_lifecycle_result.phase = 7;
      int64_t returned = oslab_sys_read(0, &byte, 1);
      oslab_lifecycle_result.input_return = returned;
      oslab_lifecycle_result.input_byte = byte;
      pause_at(8, 6);
      oslab_lifecycle_result.phase = 3;
    }
    wait_round();
  }
  oslab_lifecycle_result.command = 0;
}
static int receive(uint64_t queue, unsigned index) {
  struct oslab_mq_record record;
  for (unsigned i = 0; i < sizeof record; i++)
    ((uint8_t *)&record)[i] = 0xa5;
  int64_t rc = oslab_sys_mq_recv(queue, &record);
  oslab_lifecycle_result.operation = rc;
  for (unsigned i = 0; i < sizeof record; i++)
    ((volatile uint8_t *)&oslab_lifecycle_result.records[index])[i] =
        ((uint8_t *)&record)[i];
  return rc == 0;
}
int main(int argc, char **argv) {
  if (argc < 2)
    return 90;
  unsigned mode = (unsigned)(argv[1][0] - '0');
  if (mode > FAULT_THEN_NORMAL)
    return 91;
  if (mode == CHECK_OLD_QUEUE) {
    uint64_t old = 0;
    if (argc != 3)
      return 92;
    for (const char *p = argv[2]; *p; p++)
      old = old * 10 + (unsigned)(*p - '0');
    (void)receive(old, 0); /* 已退出owner的旧ID必须失败，且输出保持canary。 */
    oslab_lifecycle_result.queue = oslab_sys_mq_create();
    pause_at(1, 1);
    if (!receive(oslab_lifecycle_result.queue, 1))
      return 93;
    pause_at(4, 4);
    return oslab_sys_mq_destroy(oslab_lifecycle_result.queue) ? 94 : 0;
  }
  oslab_lifecycle_result.queue = oslab_sys_mq_create();
  if (oslab_lifecycle_result.queue <= 0)
    return 95;
  unsigned cycles = mode == REPEAT_CHILDREN ? 9
                    : (mode == NORMAL_THEN_FAULT || mode == FAULT_THEN_NORMAL)
                        ? 2
                        : 1;
  for (unsigned i = 0; i < cycles; i++) {
    oslab_lifecycle_result.cycle = i;
    pause_at(1, 1);
    unsigned status = mode == REPEAT_CHILDREN ? (i == 8 ? 23 : i)
                      : mode == LATE_READ     ? 7
                      : (mode == NORMAL_THEN_FAULT || mode == FAULT_THEN_NORMAL)
                          ? 0
                          : 23;
    char digits[3] = {(char)('0' + status / 10), (char)('0' + status % 10), 0};
    const char *text = status < 10 ? digits + 1 : digits;
    struct oslab_spawn_arg arg = {(uint64_t)(uintptr_t)text,
                                  status < 10 ? 1 : 2, 0};
    int trap = (mode == NORMAL_THEN_FAULT && i == 1) ||
               (mode == FAULT_THEN_NORMAL && i == 0);
    oslab_lifecycle_result.child =
        trap ? oslab_sys_spawn("lifecycle-trap", 14, 0, 1,
                               oslab_lifecycle_result.queue)
             : oslab_sys_spawn("lifecycle-c-child", 17, &arg, 2,
                               oslab_lifecycle_result.queue);
    if (oslab_lifecycle_result.child <= 0)
      return 96;
    pause_at(2, 2);
    if (mode == EXIT_OWNER) {
      oslab_lifecycle_result.phase = 3;
      return 0;
    }
    if (mode == DELETE_QUEUE) {
      oslab_lifecycle_result.operation =
          oslab_sys_mq_destroy(oslab_lifecycle_result.queue);
      if (oslab_lifecycle_result.operation)
        return 97;
      (void)receive(oslab_lifecycle_result.queue, 0);
      oslab_lifecycle_result.replacement = oslab_sys_mq_create();
    } else {
      oslab_lifecycle_result.phase =
          6; /* 真实recv可能阻塞，完成后才发布phase3。 */
      if (!receive(oslab_lifecycle_result.queue, 0))
        return 98;
    }
    pause_after_completion();
    if (!receive(mode == DELETE_QUEUE ? oslab_lifecycle_result.replacement
                                      : (uint64_t)oslab_lifecycle_result.queue,
                 1))
      return 99;
    pause_at(4, 4);
  }
  int64_t rc = oslab_sys_mq_destroy(
      mode == DELETE_QUEUE ? oslab_lifecycle_result.replacement
                           : (uint64_t)oslab_lifecycle_result.queue);
  oslab_lifecycle_result.operation = rc;
  oslab_lifecycle_result.phase = 5;
  return rc ? 100 : 0;
}
