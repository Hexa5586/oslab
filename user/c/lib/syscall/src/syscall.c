/* SPDX-License-Identifier: MIT */
#include "oslab/syscall.h"
#include "oslab/syscall_contract.h"

_Static_assert(sizeof(struct oslab_sys_timespec) == 16,
               "the basic syscall ABI timespec size drift");
_Static_assert(_Alignof(struct oslab_sys_timespec) == 8,
               "the basic syscall ABI timespec alignment drift");

#if defined(__riscv) && (__riscv_xlen == 64)

static inline int64_t invoke(uint64_t number, uint64_t arg0, uint64_t arg1,
                             uint64_t arg2, uint64_t arg3, uint64_t arg4,
                             uint64_t arg5) {
  register uint64_t a0 __asm__("a0") = arg0;
  register uint64_t a1 __asm__("a1") = arg1;
  register uint64_t a2 __asm__("a2") = arg2;
  register uint64_t a3 __asm__("a3") = arg3;
  register uint64_t a4 __asm__("a4") = arg4;
  register uint64_t a5 __asm__("a5") = arg5;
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

__attribute__((noinline)) int64_t oslab_sys_read(int32_t fd, void *buffer,
                                                 uint64_t count) {
  return invoke(OSLAB_CONTRACT_SYS_READ, (uint64_t)(int64_t)fd,
                (uint64_t)(uintptr_t)buffer, count, 0, 0, 0);
}

__attribute__((noinline)) int64_t oslab_sys_write(int32_t fd,
                                                  const void *buffer,
                                                  uint64_t count) {
  return invoke(OSLAB_CONTRACT_SYS_WRITE, (uint64_t)(int64_t)fd,
                (uint64_t)(uintptr_t)buffer, count, 0, 0, 0);
}

__attribute__((noinline, noreturn)) void oslab_sys_exit(int32_t status) {
  (void)invoke(OSLAB_CONTRACT_SYS_EXIT, (uint64_t)(int64_t)status, 0, 0, 0, 0,
               0);
  for (;;) {
    __asm__ volatile("" ::: "memory");
  }
}

__attribute__((noinline)) int64_t
oslab_sys_sleep(const struct oslab_sys_timespec *request,
                struct oslab_sys_timespec *remainder) {
  return invoke(OSLAB_CONTRACT_SYS_SLEEP, (uint64_t)(uintptr_t)request,
                (uint64_t)(uintptr_t)remainder, 0, 0, 0, 0);
}

__attribute__((noinline)) int64_t oslab_sys_yield(void) {
  return invoke(OSLAB_CONTRACT_SYS_YIELD, 0, 0, 0, 0, 0, 0);
}
