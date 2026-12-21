# 平台常量与链接地址

这些检查只做计算和读取声明。现在还用不到自己的物理页分配器。

整组调用 `oslab_judge_lab_2_group_platform_testcase()`。 本组每项开始后限时 30 秒。

## `platform.constants`　两份平台声明指的是同一台机器（自检）

分别读取 C、Rust 的 13 个常量。RAM 的起点、长度、终点为 `0x80000000`、268435456、`0x90000000`。UART 基址 `0x10000000`，占 256 字节，时钟 3686400 Hz，中断号 10。RTC 基址 `0x00101000`，占 4096 字节，初值 `2000-01-01T00:00:00`，时钟 `vm`，漂移修正 `none`。时间基准为每秒 10000000 次。

- c、rust　`oslab_judge_lab_2_case_platform_constants_testcase()`

## `platform.boundaries`　七个地址各属哪一类（自检）

`0x80000000` 和 `0x86022000` 属于保留页，`0x7ffff000` 和 `0x90000000` 在 RAM 之外。`0x86023000` 与 `0x8ffff000` 可分配。`0x86023001` 没有按页对齐。

- `oslab_judge_lab_2_case_platform_boundaries_testcase()`

## `platform.reservations`　把 11 段保留区拼起来（自检）

读取本次链接得到的地址。固件、内核映像、三段保护页、栈、堆、页表、ramdisk、API 和 ELF 占用的区域应按页对齐，连续、互不重叠，恰好到 `0x86023000` 为止。65536 页扣掉 24611 页，应余 40925 页。

- `oslab_judge_lab_2_case_platform_reservations_testcase()`
