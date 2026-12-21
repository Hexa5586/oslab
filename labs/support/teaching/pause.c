/* SPDX-License-Identifier: MIT */
/* 实验六。让同一任务从 yield 之后继续，读出暂停前写入堆中的一个字节。 */
#include <stdint.h>
#include "oslab/brk.h"
#include "oslab/syscall.h"

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    volatile uint8_t *p = oslab_sbrk(1);
    if ((uintptr_t)p == UINTPTR_MAX) return 1;
    *p = 90;

    static const char before[] = "[用户] 已写入一个字节，准备让出\n";
    if (oslab_sys_write(1, before, sizeof before - 1) != sizeof before - 1) return 2;
    if (oslab_sys_yield() != 0) return 3;

    if (*p != 90) return 4;
    static const char after[] = "[用户] 继续运行，读回 90\n";
    if (oslab_sys_write(1, after, sizeof after - 1) != sizeof after - 1) return 5;
    return 0;
}
