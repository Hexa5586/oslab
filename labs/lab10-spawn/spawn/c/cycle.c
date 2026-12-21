#include "../../common/result.h"
#include "oslab/app.h"
#include <stdint.h>
/* 父程序从 argv[1] 取用例序号。 */
volatile uint64_t spawn_data_anchor = 1;
static void log_step(const char *text) { (void)oslab_sys_write(1, text, oslab_strlen(text)); }
static int64_t launch(uint64_t queue) {
  static const char a[] = "alpha", b[] = "two words", c[] = "";
  struct oslab_spawn_arg args[3] = {{(uint64_t)(uintptr_t)a, 5, 0},
                                    {(uint64_t)(uintptr_t)b, 9, 0},
                                    {(uint64_t)(uintptr_t)c, 0, 0}};
  return oslab_sys_spawn("spawn-c-child", sizeof("spawn-c-child") - 1, args, 4, queue);
}
static void decimal(uint64_t n, char out[21]) {
  char tmp[20];
  unsigned used = 0;
  do {
    tmp[used++] = (char)('0' + n % 10);
    n /= 10;
  } while (n);
  for (unsigned i = 0; i < used; i++)
    out[i] = tmp[used - i - 1];
  out[used] = 0;
}
static int ordinary(uint64_t q, struct oslab_mq_message *message) {
  struct oslab_mq_record rec;
  oslab_memset(&rec, 0, sizeof(rec));
  int64_t sent = oslab_sys_mq_send(q, message);
  app_fact(sent);
  /* 发送失败时别再接收，否则可能睡在空队列上。 */
  if (sent != 0) {
    log_step("[实验十/C] 没发出 n，停止接收\n");
    return 0;
  }
  app_fact(oslab_sys_mq_recv(q, &rec));
  app_fact(rec.kind == 1 && rec.payload_length == 1 && rec.payload[0] == 'n');
  return 1;
}
static void completion(uint64_t q, uint64_t child) {
  struct oslab_mq_record rec;
  oslab_memset(&rec, 0, sizeof(rec));
  app_fact(oslab_sys_mq_recv(q, &rec));
  app_fact(rec.kind);
  app_fact(rec.source_task_id == child);
  app_fact(rec.completion_status);
  app_fact(rec.completion_reason);
  app_fact(rec.payload_length);
  app_fact(rec.reserved_zero);
  int zero = 1;
  for (unsigned i = 0; i < 64; i++)
    if (rec.payload[i])
      zero = 0;
  app_fact(zero);
}
/* argc=32，包括程序名。前 15 项额外参数各占 256 字节（含 NUL），
 * 第 16 项补足剩余字节，最后 15 项是空串，每项只占一个 NUL。 */
static int limits(uint64_t q) {
  static const char name[] = "spawn-c-child";
  uint8_t bytes[255];
  oslab_memset(bytes, 'x', sizeof bytes);
  oslab_memcpy(bytes, "中", 3);
  struct oslab_spawn_arg args[32];
  oslab_memset(args, 0, sizeof args);
  for (unsigned i = 0; i < 16; ++i)
    args[i] = (struct oslab_spawn_arg){(uint64_t)(uintptr_t)bytes, 255, 0};
  args[15].length = 4096 - sizeof name - 15 * 256 - 15 - 1;

  /* 先单独超过个数，再单独超过总字节数。两次都不应占用队列。 */
  args[15].length--;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, args, 33, q));
  args[15].length += 2;
  app_fact(oslab_sys_spawn(name, sizeof name - 1, args, 32, q));
  args[15].length--;
  int64_t child = oslab_sys_spawn(name, sizeof name - 1, args, 32, q);
  app_fact(child);
  if (child <= 0)
    return 0;
  /* 返回以后，子任务不能再依赖父任务的描述符或内容。 */
  oslab_memset(bytes, 'y', sizeof bytes);
  oslab_memset(args, 0, sizeof args);
  completion(q, child);
  return 1;
}
int main(int argc, char **argv) {
  app_begin();
  app_fact(argc);
  app_fact(spawn_data_anchor == 1 && argv && argv[0] && argv[1] && !argv[2]);
  if (argc != 2 || !argv || !argv[1])
    return 1;
  unsigned which = (unsigned)(argv[1][0] - '0');
  if (which >= 6)
    return 2;
  log_step("[实验十/C] 建主队列和备用队列\n");
  int64_t q = oslab_sys_mq_create(), spare = oslab_sys_mq_create();
  app_fact(q);
  app_fact(spare);
  app_fact(q != spare);
  if (q <= 0 || spare <= 0)
    return 3;
  struct oslab_mq_message msg;
  oslab_memset(&msg, 0, sizeof(msg));
  msg.payload_length = 1;
  msg.payload[0] = 'n';
  if (which == 2) {
    log_step("[实验十/C] 先在主队列里放一个 n，再试着启动\n");
    app_fact(oslab_sys_mq_send(q, &msg));
    app_fact(launch(q));
    struct oslab_mq_record rec;
    oslab_memset(&rec, 0, sizeof(rec));
    app_fact(oslab_sys_mq_recv(q, &rec));
    app_fact(rec.kind == 1 && rec.payload_length == 1 && rec.payload[0] == 'n');
  }
  int64_t child;
  if (which == 1) {
    log_step("[实验十/C] 把备用队列号传给子任务\n");
    char text[21];
    decimal(spare, text);
    struct oslab_spawn_arg arg = {(uint64_t)(uintptr_t)text, oslab_strlen(text), 0};
    child = oslab_sys_spawn("spawn-c-owner", sizeof("spawn-c-owner") - 1, &arg, 2, q);
  } else
    child = launch(q);
  app_fact(child);
  if (child <= 0)
    return 4;
  if (which == 3 || which == 5) {
    log_step("[实验十/C] 再试主队列和备用队列\n");
    app_fact(launch(q));
    app_fact(launch(spare));
  }
  if (which == 4 || which == 5) {
    log_step("[实验十/C] 通知还没取走，试发一条普通消息\n");
    app_fact(oslab_sys_mq_send(q, &msg));
  }
  log_step("[实验十/C] 等子任务的退出通知\n");
  completion(q, child);
  if (!ordinary(q, &msg))
    return 6;
  if (which == 0 && !limits(q))
    return 7;
  if (which == 1 && !ordinary(spare, &msg))
    return 6;
  if (which == 5) {
    log_step("[实验十/C] 在原队列上再启动一次\n");
    int64_t next = launch(q);
    app_fact(next);
    app_fact(next != child);
    if (next <= 0)
      return 5;
    completion(q, next);
    if (!ordinary(q, &msg))
      return 6;
  }
  app_fact(oslab_sys_mq_destroy(spare));
  app_fact(oslab_sys_mq_destroy(q));
  app_complete();
  return 0;
}
