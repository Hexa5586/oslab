#ifndef OSLAB_GRAPHICS_RESULT_H
#define OSLAB_GRAPHICS_RESULT_H
#include <stdint.h>
/* 本组用户程序与 S 态调用者约定的结果页。S 写 command，用户程序写其余字段。 */
struct graphics_result {
  int64_t returned, error;
  uint64_t phase, command, calls, unchanged, count;
  uint64_t data[32]; /* 最多保存 16 条记录，便于一次读回整批。 */
  int64_t original, partial, wrapped, narrow, short_frame;
  int64_t empty_bad_address, capacity_zero, capacity_large, capacity_overflow,
      flags;
  int64_t early, key_range, key_sentinel, key_wrapped, key_one, key_three;
};
#endif
