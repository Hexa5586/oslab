// SPDX-License-Identifier: MIT
#include "oslab/mq.h"
#include "oslab/spawn.h"
#include "oslab/syscall.h"
#include "probe.h"

__attribute__((used, section(".concurrent_probe"))) volatile struct concurrent_probe
    CONCURRENT_ISOLATION_PROBE = {.tag = PROBE_INITIAL};
#define probe CONCURRENT_ISOLATION_PROBE

static inline uint64_t ticks(void) {
  uint64_t value;
  __asm__ volatile("rdtime %0" : "=r"(value));
  return value;
}

/* 这里没有系统调用，也不让出 CPU。万一时钟抢占失效，10 秒后退出并报错，
 * 以免测一次抢占就把后续命令都卡住。平时看到 S 写回的标志就结束。 */
__attribute__((noinline, used)) int concurrent_pure_compute(void) {
  uint64_t start = ticks();
  while (!probe.command) {
    probe.counter++;
    if (!(probe.counter & 0xffff) && ticks() - start >= UINT64_C(100000000))
      return 0;
  }
  return probe.command == STOP_COUNTING && probe.counter > 0;
}

static int write_text(const char *text, uint64_t length) {
  return oslab_sys_write(1, text, length) == (int64_t)length;
}

#define report_error(message)                                                                  \
  ((void)write_text("CONCURRENT ERROR " message "\n",                                          \
                    sizeof("CONCURRENT ERROR " message "\n") - 1))

static int one_completion(uint64_t queue, uint64_t child) {
  struct oslab_mq_record event;
  if (oslab_sys_mq_recv(queue, &event) != 0 || !oslab_mq_is_completion(&event) ||
      event.source_task_id != child || event.completion_status != 0 ||
      event.completion_reason != OSLAB_MQ_COMPLETION_REASON_NORMAL_EXIT ||
      event.payload_length != 0 || event.reserved_zero != 0) {
    report_error("C 没有收到来自 Rust 的正常退出通知，检查来源、状态、原因和零字段");
    return 0;
  }
  for (unsigned i = 0; i < sizeof(event.payload); ++i)
    if (event.payload[i]) {
      report_error("退出通知中 payload 应全部为零");
      return 0;
    }

  /* 给自己发一个普通字节。若内核重复投递了完成通知，下一条就读不到它。 */
  const struct oslab_mq_message end = {
      .requested_kind = 0, .payload_length = 1, .payload = {'!'}};
  if (oslab_sys_mq_send(queue, &end) || oslab_sys_mq_recv(queue, &event)) {
    report_error("C 收取通知后，原队列应能继续收发普通消息");
    return 0;
  }
  if (oslab_mq_is_completion(&event)) {
    report_error("同一子任务的完成通知出现了两次，第二条应是普通消息 !");
    return 0;
  }
  if (event.kind != OSLAB_MQ_RECORD_KIND_ORDINARY || event.payload_length != 1 ||
      event.payload[0] != '!') {
    report_error("收到退出通知后又发了一个 !，队首消息的内容不符");
    return 0;
  }
  return 1;
}

static int run_case(uint64_t queue) {
  static const char start[] = "CONCURRENT COMPUTE_START\n";
  static const char done[] = "CONCURRENT COMPUTE_DONE\n";
  static const char isolated[] = "CONCURRENT ISOLATION_OK\n";
  static const char complete[] = "CONCURRENT COMPLETION_OK\n";
  int64_t child =
      oslab_sys_spawn("concurrent-actor", sizeof("concurrent-actor") - 1, 0, 1, queue);
  if (child <= 0) {
    report_error("C 调用 spawn 没能启动 concurrent-actor");
    return 33;
  }
  probe.child = (uint64_t)child;
  if (!write_text(start, sizeof(start) - 1))
    return 32;
  int stopped = concurrent_pure_compute();
  if (!write_text(done, sizeof(done) - 1))
    return 34;
  if (!stopped) {
    report_error("C 计数 10 秒仍未收到停止标志，请先查时钟抢占与用户页写回");
    return 35;
  }
  if (probe.tag != PROBE_INITIAL) {
    report_error("Rust 改写了 0x40000，C 的值也跟着变了");
    return 35;
  }
  if (!one_completion(queue, (uint64_t)child))
    return 36;
  if (!write_text(isolated, sizeof(isolated) - 1) ||
      !write_text(complete, sizeof(complete) - 1))
    return 38;
  return 0;
}

int main(void) {
  int64_t queue = oslab_sys_mq_create();
  if (queue <= 0) {
    report_error("C 无法创建完成队列");
    return 31;
  }
  int status = run_case((uint64_t)queue);
  int64_t rc = oslab_sys_mq_destroy((uint64_t)queue);
  return status ? status : rc ? 37 : 0;
}
