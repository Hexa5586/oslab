#ifndef OSLAB_GUEST_CASE_H
#define OSLAB_GUEST_CASE_H
#include <stdint.h>
/* U-mode testcase diagnostics, using only the existing write syscall. One
 * bounded write keeps a marker together when other real tasks also write.
 * These local results never replace the host's original feature oracle. */
static inline void oslab_guest_case_line(const char *id, const char *variant,
                                         const char *suffix) {
  char line[384]; uint64_t n = 0;
  const char *parts[] = {"\n========== OSLAB TEST CASE ", id,
    variant && *variant ? "::" : "", variant ? variant : "", suffix, " ==========\n"};
  for (unsigned i = 0; i < 6; ++i)
    for (const char *p = parts[i]; *p; ++p) {
      if (n == sizeof line) return;
      line[n++] = *p;
    }
  register uint64_t a0 __asm__("a0") = 1;
  register const char *a1 __asm__("a1") = line;
  register uint64_t a2 __asm__("a2") = n;
  register uint64_t a7 __asm__("a7") = 64;
  __asm__ volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a7) : "memory");
}
static inline void oslab_guest_case_start(const char *id, const char *variant) {
  oslab_guest_case_line(id, variant, " START");
}
static inline void oslab_guest_case_end(const char *id, const char *variant, int status) {
  oslab_guest_case_line(id, variant, status ? " END RESULT: FAIL" : " END RESULT: PASS");
}
#endif
