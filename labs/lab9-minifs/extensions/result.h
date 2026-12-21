/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_MINIFS_EXTENSION_RESULT_H
#define OSLAB_MINIFS_EXTENSION_RESULT_H

#include <stdint.h>

/* 用户任务依次记下实际返回值和字节比较结果。回收前，调用者通过任务地址空间读回。
 */
struct extension_result {
  uint64_t count;
  int64_t values[12];
};
#endif
