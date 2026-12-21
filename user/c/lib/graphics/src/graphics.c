/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_ENABLE_GRAPHICS_V1
#error "compile this source only for an explicitly enabled graphics v1 profile"
#endif

#include "oslab/graphics.h"

int oslab_graphics_errno;

#if defined(__riscv) && (__riscv_xlen == 64)
static int64_t invoke(uint64_t number, uint64_t arg0, uint64_t arg1,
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

static int positive_errno(int64_t result) {
  /* 先用无符号运算取绝对值，避免最小负数溢出。只有 1 到 4095 是合法错误号。 */
  uint64_t value = UINT64_C(0) - (uint64_t)result;
  return value <= OSLAB_GRAPHICS_ERRNO_MAX ? (int)value
                                           : (int)OSLAB_GRAPHICS_ERRNO_EINVAL;
}

__attribute__((noinline)) int oslab_graphics_display_submit(
    const uint8_t *pixels, uint64_t byte_len, uint32_t width, uint32_t height,
    uint32_t format) {
  int64_t result = invoke(OSLAB_GRAPHICS_SYS_DISPLAY_SUBMIT,
                          (uint64_t)(uintptr_t)pixels, byte_len, width, height,
                          format, 0);
  if (result < 0) {
    oslab_graphics_errno = positive_errno(result);
    return -1;
  }
  if (result != 0) {
    oslab_graphics_errno = (int)OSLAB_GRAPHICS_ERRNO_EINVAL;
    return -1;
  }
  return 0;
}

__attribute__((noinline)) int64_t oslab_graphics_input_read(
    struct oslab_graphics_event *events, uint64_t capacity, uint64_t flags) {
  int64_t result = invoke(OSLAB_GRAPHICS_SYS_INPUT_READ,
                          (uint64_t)(uintptr_t)events, capacity, flags, 0, 0, 0);
  if (result < 0) {
    oslab_graphics_errno = positive_errno(result);
    return -1;
  }
  if ((uint64_t)result > capacity || (uint64_t)result > OSLAB_GRAPHICS_INPUT_MAX_RECORDS) {
    oslab_graphics_errno = (int)OSLAB_GRAPHICS_ERRNO_EINVAL;
    return -1;
  }
  return result;
}
