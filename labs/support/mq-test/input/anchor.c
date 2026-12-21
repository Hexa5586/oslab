/*
 * Load anchor shared by every role ELF: retain nonempty text, initialized data,
 * and zero-filled data segments even for the smallest role source. This keeps
 * the ELF loader's segment checks meaningful; it is not queue state or a queue
 * owner.
 */
static const char marker[] = "MQW1";
static volatile unsigned char initialized = 1;
static volatile unsigned char zero_filled;

void oslab_workload_anchor(void) {
  zero_filled = (unsigned char)marker[initialized];
}

/* 无标准库U输入的普通内存支持，Rust编译器可生成这些调用。
 * 它只操作角色自己的用户内存，不实现队列或替代学生user-copy。 */
#include <stddef.h>
void *memset(void *destination, int byte, size_t bytes) {
  volatile unsigned char *p = destination;
  for (size_t i = 0; i < bytes; ++i)
    p[i] = (unsigned char)byte;
  return destination;
}
void *memcpy(void *destination, const void *source, size_t bytes) {
  unsigned char *out = destination;
  const unsigned char *in = source;
  for (size_t i = 0; i < bytes; ++i)
    out[i] = in[i];
  return destination;
}
