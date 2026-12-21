/* SPDX-License-Identifier: MIT */
#include "oslab/brk.h"
#include "oslab/brk_contract.h"

_Static_assert(sizeof(uintptr_t) == 8, "the brk/sbrk ABI requires RV64 pointers");
_Static_assert(sizeof(int64_t) == 8, "the brk/sbrk ABI requires signed 64-bit increments");

int oslab_errno;

#if defined(__riscv) && (__riscv_xlen == 64)
static uintptr_t invoke_brk(uintptr_t requested) {
  register uintptr_t a0 __asm__("a0") = requested;
  register uintptr_t a1 __asm__("a1") = 0;
  register uintptr_t a2 __asm__("a2") = 0;
  register uintptr_t a3 __asm__("a3") = 0;
  register uintptr_t a4 __asm__("a4") = 0;
  register uintptr_t a5 __asm__("a5") = 0;
  register uintptr_t a6 __asm__("a6") = 0;
  register uintptr_t a7 __asm__("a7") = OSLAB_CONTRACT_SYS_BRK;
  __asm__ volatile("ecall"
                   : "+r"(a0)
                   : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a6),
                     "r"(a7)
                   : "memory");
  return a0;
}
#else
#error "this user library requires an RV64 target"
#endif

__attribute__((noinline)) uintptr_t oslab_sys_brk(uintptr_t requested) {
  return invoke_brk(requested);
}

static void *fail(void) {
  oslab_errno = OSLAB_CONTRACT_ENOMEM;
  return (void *)UINTPTR_MAX;
}

__attribute__((noinline)) void *oslab_sbrk(int64_t increment) {
  uintptr_t old_break = oslab_sys_brk(0);
  uintptr_t requested;

  if (old_break > INT64_MAX)
    return fail();
  if (increment == 0)
    return (void *)old_break;
  if (increment > 0) {
    if (old_break > (uintptr_t)INT64_MAX - (uint64_t)increment)
      return fail();
    requested = old_break + (uint64_t)increment;
  } else {
    /* 直接对 INT64_MIN 取负会溢出。先加 1 再取负，最后用无符号数补回 1。 */
    uint64_t magnitude = (uint64_t)(-(increment + 1)) + 1;
    if (old_break < magnitude)
      return fail();
    requested = old_break - magnitude;
  }
  if (oslab_sys_brk(requested) != requested)
    return fail();
  return (void *)old_break;
}
