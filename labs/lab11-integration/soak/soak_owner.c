/* SPDX-License-Identifier: MIT */
#include "../../support/kernel-test/guest-case.h"
#include "oslab/mq.h"
#include "oslab/spawn.h"
#include "oslab/syscall.h"
#include "oslab/string.h"
#include <stdint.h>

#ifndef SOAK_CYCLES
#error "SOAK_CYCLES is required"
#endif

/* 前 8 个字记轮次、已收条数和结束情况，后面按顺序放子任务号。 */
volatile uint64_t oslab_soak_result[8 + SOAK_CYCLES] = {0x4f534c534f414b31, 1, 0, 0, 0, 0, 0,
                                                        (uint64_t)-99};
static struct oslab_mq_record record;
static uint64_t child_ids[SOAK_CYCLES];

static int write_bytes(const char *bytes, uint64_t length) {
  return oslab_sys_write(1, bytes, length) == (int64_t)length;
}

static int write_uint(uint64_t value) {
  char digits[20];
  unsigned count = 0;
  do {
    digits[count++] = (char)('0' + value % 10);
    value /= 10;
  } while (value != 0 && count < sizeof(digits));
  while (count > 0) {
    --count;
    if (!write_bytes(&digits[count], 1))
      return 0;
  }
  return 1;
}

static int completion(uint64_t queue, uint64_t child, int32_t status) {
  if (oslab_sys_mq_recv(queue, &record) != 0 || !oslab_mq_is_completion(&record) ||
      record.source_task_id != child || record.completion_status != status ||
      record.completion_reason != OSLAB_MQ_COMPLETION_REASON_NORMAL_EXIT ||
      record.payload_length != 0 || record.reserved_zero != 0)
    return 0;
  for (unsigned i = 0; i < OSLAB_MQ_PAYLOAD_BYTES; ++i)
    if (record.payload[i] != 0)
      return 0;
  return 1;
}

static int run_owner(int argc, char **argv) {
  if (argc != 2 || argv == 0 || argv[1] == 0)
    return 90;
  uint64_t run_id = 0;
  if (argv[1][0] < '0' || argv[1][0] > '3' || argv[1][1] != 0)
    return 90;
  run_id = (uint64_t)(argv[1][0] - '0');
  oslab_soak_result[3] = run_id;
  oslab_soak_result[4] = 1;
  int64_t queue = oslab_sys_mq_create();
  if (queue <= 0)
    return 91;
  static const char step[] = "[C] 启动一个子任务，核对它的退出通知，再启动下一个。\n";
  (void)oslab_sys_write(1, step, sizeof step - 1);
  for (uint64_t i = 0; i < SOAK_CYCLES; ++i) {
    int32_t status = (int32_t)(i % 8);
    char status_text = (char)('0' + status);
    struct oslab_spawn_arg arg = {
        .bytes = (uint64_t)(uintptr_t)&status_text,
        .length = 1,
        .reserved_zero = 0,
    };
    int64_t child = oslab_sys_spawn("soak-c-child", 12, &arg, 2, (uint64_t)queue);
    if (child <= 0)
      return 92;
    for (uint64_t prior = 0; prior < i; ++prior)
      if (child_ids[prior] == (uint64_t)child)
        return 93;
    child_ids[i] = (uint64_t)child;
    if (!completion((uint64_t)queue, (uint64_t)child, status))
      return 94;
    oslab_soak_result[8 + i] = (uint64_t)child;
    oslab_soak_result[5] = i + 1;
    if (!write_bytes("SOAK_ID C run=", 14) || !write_uint(run_id) ||
        !write_bytes(" cycle=", 7) || !write_uint(i) || !write_bytes(" task_id=", 9) ||
        !write_uint((uint64_t)child) || !write_bytes("\n", 1))
      return 95;
  }
  /* 前255次完成后的下一次spawn会拒绝非空保留队列；最后一次再以普通FIFO
   * 哨兵确认没有额外完成，不能靠destroy丢弃最后一条重复记录。 */
  struct oslab_mq_message marker;
  oslab_memset(&marker, 0, sizeof marker);
  marker.payload_length = 1;
  marker.payload[0] = 0x5a;
  if (oslab_sys_mq_send((uint64_t)queue, &marker) != 0 ||
      oslab_sys_mq_recv((uint64_t)queue, &record) != 0 || record.kind != 1 ||
      record.payload_length != 1 || record.payload[0] != 0x5a || record.completion_status ||
      record.completion_reason || record.reserved_zero)
    return 98;
  for (unsigned i = 1; i < 64; i++)
    if (record.payload[i])
      return 98;
  int64_t destroyed = oslab_sys_mq_destroy((uint64_t)queue);
  oslab_soak_result[7] = (uint64_t)destroyed;
  if (destroyed != 0)
    return 96;
  if (!write_bytes("SOAK_C_RUN_OK run=", 18) || !write_uint(run_id) ||
      !write_bytes(" cycles=", 8) || !write_uint(SOAK_CYCLES) ||
      !write_bytes(" unique_ids=", 12) || !write_uint(SOAK_CYCLES) ||
      !write_bytes(" completions=", 13) || !write_uint(SOAK_CYCLES) ||
      !write_bytes(" queue_destroyed=1\n", 19))
    return 97;
  return 0;
}

int main(int argc, char **argv) {
  oslab_guest_case_start("soak.repeated-c", "c");
  int status = run_owner(argc, argv);
  oslab_guest_case_end("soak.repeated-c", "c", status);
  /* 在任务退出前让 S 态读走这一轮的记录。 */
  oslab_soak_result[6] = 1;
  oslab_sys_yield();
  return status;
}
