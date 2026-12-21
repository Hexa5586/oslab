/* SPDX-License-Identifier: MIT */
#include "oslab/mq.h"

#if defined(__riscv) && (__riscv_xlen == 64)

static inline int64_t invoke(uint64_t number, uint64_t arg0, uint64_t arg1) {
  register uint64_t a0 __asm__("a0") = arg0;
  register uint64_t a1 __asm__("a1") = arg1;
  register uint64_t a2 __asm__("a2") = 0;
  register uint64_t a3 __asm__("a3") = 0;
  register uint64_t a4 __asm__("a4") = 0;
  register uint64_t a5 __asm__("a5") = 0;
  register uint64_t a6 __asm__("a6") = 0;
  register uint64_t a7 __asm__("a7") = number;

  __asm__ volatile("ecall"
                   : "+r"(a0)
                   : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a6),
                     "r"(a7)
                   : "memory");
  return (int64_t)a0;
}

#else
#error "this user library requires an RV64 target"
#endif

__attribute__((noinline)) int64_t oslab_sys_mq_create(void) {
  return invoke(OSLAB_SYS_MQ_CREATE, 0, 0);
}

__attribute__((noinline)) int64_t
oslab_sys_mq_send(uint64_t queue_id, const struct oslab_mq_message *message) {
  return invoke(OSLAB_SYS_MQ_SEND, queue_id, (uint64_t)(uintptr_t)message);
}

__attribute__((noinline)) int64_t
oslab_sys_mq_recv(uint64_t queue_id, struct oslab_mq_record *record) {
  return invoke(OSLAB_SYS_MQ_RECV, queue_id, (uint64_t)(uintptr_t)record);
}

__attribute__((noinline)) int64_t oslab_sys_mq_destroy(uint64_t queue_id) {
  return invoke(OSLAB_SYS_MQ_DESTROY, queue_id, 0);
}
