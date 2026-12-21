/* 两段真实用户进展：phase1暂停，解除后实际计算并到phase2；再解除才exit。
 * 取消场景先完成队列删除/owner join，之后才允许phase2，证明取消没有杀子任务。
 */
#include "oslab/syscall.h"
#include "result.h"
#include <stdint.h>
volatile struct lifecycle_result oslab_lifecycle_result;
static void wait_command(uint64_t value) {
  while (oslab_lifecycle_result.command != value) {
    if (oslab_lifecycle_result.command == 255)
      oslab_sys_exit(120);
    if (value == 1 && oslab_lifecycle_result.command == 3) {
      /* 普通S调用在取消关联前后安排本段。子任务失权时应返回EBADF，
       * 原owner退出后仍可读取。判定来自read的实际返回及缓冲字节。
       * phase7和canary先发布，read真正返回后才发布phase8。 */
      uint8_t byte = 0xa5;
      oslab_lifecycle_result.operation = -99;
      oslab_lifecycle_result.replacement = byte;
      oslab_lifecycle_result.phase = 7;
      int64_t returned = oslab_sys_read(0, &byte, 1);
      oslab_lifecycle_result.operation = returned;
      oslab_lifecycle_result.replacement = byte;
      oslab_lifecycle_result.phase = 8;
      wait_command(4);
      oslab_lifecycle_result.command = 0;
      oslab_lifecycle_result.phase = 1;
    }
    if (oslab_lifecycle_result.command == 7) {
      const struct oslab_sys_timespec delay = {0, 1000000};
      (void)oslab_sys_sleep(&delay, 0);
    } else {
      (void)oslab_sys_yield();
    }
  }
}
int main(int argc, char **argv) {
  static const char entered[] = "[生命周期U] 子任务进入等待。\n";
  if (oslab_sys_write(1, entered, sizeof entered - 1) != sizeof entered - 1)
    return 113;
  if (argc != 2)
    return 110;
  unsigned status = 0;
  for (const char *p = argv[1]; *p; p++)
    status = status * 10 + (unsigned)(*p - '0');
  oslab_lifecycle_result.phase = 1;
  wait_command(1);
  uint64_t value = 1;
  for (unsigned i = 1; i <= 23; i++)
    value = value * 3 + i;
  oslab_lifecycle_result.continued = value;
  oslab_lifecycle_result.phase = 2;
  wait_command(2);
  return (int)status;
}
