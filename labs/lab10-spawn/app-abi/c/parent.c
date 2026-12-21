#include "../../common/result.h"
#include "oslab/app.h"
#include <stdint.h>
extern void app_abi_anchor(void);
/* 每次只改一处。最后仍用这条队列启动正常的子任务。 */
static void invalid_arguments(uint64_t q) {
  static const char name[] = "app-abi-c-child";
  static const uint8_t truncated[] = {0xe4, 0xb8};
  static const uint8_t embedded[] = {'a', 0, 'b'};
  uint8_t long_arg[256];
  oslab_memset(long_arg, 'x', sizeof long_arg);
  struct oslab_spawn_arg arg = {(uint64_t)(uintptr_t)"x", 1, 0};
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 1, q));
  arg.reserved_zero = 1;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 2, q));
  arg.reserved_zero = 0;
  arg.bytes = (uint64_t)(uintptr_t)truncated;
  arg.length = sizeof truncated;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 2, q));
  arg.bytes = (uint64_t)(uintptr_t)embedded;
  arg.length = sizeof embedded;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 2, q));
  arg.bytes = (uint64_t)(uintptr_t)long_arg;
  arg.length = sizeof long_arg;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 2, q));

  /* 这两个地址只交给 ecall。前一个描述符仅头八字节可读，
   * 后一个描述符本身有效，指向的五字节参数却有一字节在栈外。 */
  const uintptr_t top = UINT64_C(0x3fffff0000);
  app_fact(
      oslab_sys_spawn(name, sizeof name - 1, (const struct oslab_spawn_arg *)(top - 8), 2, q));
  arg.bytes = top - 4;
  arg.length = 5;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 2, q));
  arg.bytes = UINT64_MAX - 1;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, &arg, 2, q));
}

int main(int argc, char **argv) {
  app_abi_anchor();
  app_begin();
  app_fact(argc);
  app_fact(argv && argv[0] && !argv[1]);
  int64_t queue = oslab_sys_mq_create();
  app_fact(queue);
  if (queue <= 0)
    return 1;
  app_fact(oslab_sys_write(3, "x", 1));
  app_fact(oslab_sys_spawn("app-abi-not-installed", sizeof("app-abi-not-installed") - 1, 0, 1,
                           queue));
  struct oslab_spawn_arg args[2] = {{(uint64_t)(uintptr_t)"alpha", 5, 0},
                                    {(uint64_t)(uintptr_t)"two words", 9, 0}};
  app_fact(oslab_sys_spawn("app-abi-c-child", sizeof("app-abi-c-child") - 1, args, 0, queue));
  invalid_arguments(queue);
  uint8_t unused = 0;
  app_fact(oslab_sys_file_read("app-abi-not-installed", sizeof("app-abi-not-installed") - 1,
                               &unused, 1));
  static const char wait[] = "[实验十/C] 用正确的参数再试一次\n";
  app_fact(oslab_sys_write(1, wait, sizeof(wait) - 1) == sizeof(wait) - 1);
  int64_t child =
      oslab_sys_spawn("app-abi-c-child", sizeof("app-abi-c-child") - 1, args, 3, queue);
  app_fact(child);
  if (child <= 0)
    return 2;
  struct oslab_mq_record rec;
  oslab_memset(&rec, 0, sizeof(rec));
  app_fact(oslab_sys_mq_recv(queue, &rec));
  app_fact(rec.kind);
  app_fact(rec.source_task_id == (uint64_t)child);
  app_fact(rec.completion_status);
  app_fact(rec.completion_reason);
  app_fact(rec.payload_length);
  app_fact(rec.reserved_zero);
  int zero = 1;
  for (unsigned i = 0; i < 64; i++)
    if (rec.payload[i])
      zero = 0;
  app_fact(zero);
  app_fact(oslab_sys_mq_destroy(queue));
  static const char done[] = "[实验十/C] 父任务准备退出\n";
  app_fact(oslab_sys_write(1, done, sizeof(done) - 1) == sizeof(done) - 1);
  app_complete();
  return 0;
}
