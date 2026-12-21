/* SPDX-License-Identifier: MIT */
#ifndef COURSE_CONCURRENT_PROBE_H
#define COURSE_CONCURRENT_PROBE_H

#include <stdint.h>
#define PROBE_VA UINT64_C(0x40000)
#define PROBE_INITIAL UINT64_C(0x504152454e545f31)
#define PROBE_ACTOR UINT64_C(0x4143544f525f3031)
#define START_ACTOR 1
#define STOP_COUNTING 2

/* 两个用户程序各有一份。只有 S 态调用者在 run_once 返回后写 command。 */
struct concurrent_probe {
  uint64_t tag;     /* 初值相同，只有 Rust 改写。 */
  uint64_t child;   /* C 得到的子任务号 */
  uint64_t counter; /* C 处在纯计算循环内时递增 */
  uint64_t stage;   /* Rust 已打印的 ACTOR 行数 */
  uint64_t command;
};

#endif
