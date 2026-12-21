/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_BRK_H
#define OSLAB_BRK_H

#include <stdint.h>

/**
 * @brief 按地址调整当前任务的堆尾，新堆尾本身不属于堆内可访问区。
 * @param[in] requested 传 0 查询。目标地址可从初始堆尾取到 `0x3ffffdf000`，含两端，以字节为单位，增长不能覆盖已有的其他映射。
 * @return 成功返回实际堆尾，拒绝请求时返回原堆尾。判断成功与否要把实际地址和目标地址比较。
 * @pre 在课程用户态调用。与其他用堆代码协调，收缩前先结束所有对将被收回区域的访问。
 */
uintptr_t oslab_sys_brk(uintptr_t requested);

/**
 * @brief 按有符号字节增量移动堆尾。先查询旧地址，再检查新地址能否到达。
 * @param[in] increment 正数增长，负数收缩，0 只查询。旧堆尾加增量不能溢出，结果从堆起点到 `0x3ffffdf000`，含两端。
 * @return 成功返回原堆尾，保留原错误号。失败返回 `(void *)-1`，把 `oslab_errno` 置为 `ENOMEM`（12）。
 * @pre 调用期间独占堆的调整权，缩堆前不再持有依赖待收回字节的引用或指针。
 */
void *oslab_sbrk(int64_t increment);
extern int oslab_errno;

#endif
