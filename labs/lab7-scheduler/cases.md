# 看另一个任务能不能继续工作

每项都有 C 和 Rust 两种用户程序。内核调用者在调度回合之间借用任务空间查看程序写下的计数和标记。要求退出时各自的记录完整，任务能回收，空闲页数恢复。每一步花几个时间片由实际运行决定。

整组调用 `oslab_judge_lab_7_group_scheduler_testcase()`。

## `sched.preempt · SCHED-01`　不让出，也能被打断

两任务都在做没有系统调用的计算。先运行的任务已经开始且还没结束时，另一个也应取得进展。给两边写入停止请求，再运行到退出。

- 全部　`oslab_judge_lab_7_case_sched_preempt_testcase()`
- C　`oslab_judge_lab_7_case_sched_preempt_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_preempt_Rust_testcase()`

## `sched.rr · SCHED-02`　得到一次机会后还能再轮到

两边都开始计数后各记下一次进度。在停止之前，两边的计数都应继续增长。最后通知两边停止，运行并回收。

- 全部　`oslab_judge_lab_7_case_sched_rr_testcase()`
- C　`oslab_judge_lab_7_case_sched_rr_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_rr_Rust_testcase()`

## `sched.sleep · SCHED-03`　一个任务睡眠，另一个任务计算

A 在 `sleep` 前后各读一次时钟。等 A 记下起始时间，B 才开始计数，第一次加一后也读一次钟。B 的读数离起点应小于 2000000 拍，A 的两次读数至少相差 2000000 拍（200 毫秒），调用返回 0。

- 全部　`oslab_judge_lab_7_case_sched_sleep_testcase()`
- C　`oslab_judge_lab_7_case_sched_sleep_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_sleep_Rust_testcase()`

## `sched.idle · SCHED-04`　无人可运行时也要记得唤醒

只创建睡眠任务，让它等 200 毫秒。确认它已经睡下再运行到结束，时钟差应至少为 2000000，调用返回 0。

- 全部　`oslab_judge_lab_7_case_sched_idle_testcase()`
- C　`oslab_judge_lab_7_case_sched_idle_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_idle_Rust_testcase()`

## `sched.input-wait · SCHED-05`　等一个小写 q

前台的 A 用四字节缓冲区等输入，B 做完计算。先 `join(B)`，它应正常退出，状态为 0，A 还在等。再送入 `q`。A 的 `read` 返回 1，首字节是 `q`，后三个字节不变。

- 全部　`oslab_judge_lab_7_case_sched_input_wait_testcase()`
- C　`oslab_judge_lab_7_case_sched_input_wait_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_input_wait_Rust_testcase()`

## `sched.isolation · SCHED-06`　同一地址上的两份计数

两个任务在相同的虚拟地址保存不同的标记。两边都有进度且能继续增长。查表应得到不同的物理页，标记互不串换。通知停止后两者均正常退出，状态为 0。

- 全部　`oslab_judge_lab_7_case_sched_isolation_testcase()`
- C　`oslab_judge_lab_7_case_sched_isolation_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_isolation_Rust_testcase()`

## `sched.reclaim · SCHED-07`　为什么两次都拿到 23

分别给两个任务传入 `exit`、“中”、角色字母（A 或 B）和空串，创建后改写原缓冲区。两边应当从用户栈读到各自的四项。以 `-233` 和 `0x117` 退出，两次 `join` 都返回 0，`reason=1`，低八位都是 23。再用旧编号 `join` 或查询空间，返回 `-2`，不改输出。

- 全部　`oslab_judge_lab_7_case_sched_reclaim_testcase()`
- C　`oslab_judge_lab_7_case_sched_reclaim_C_testcase()`
- Rust　`oslab_judge_lab_7_case_sched_reclaim_Rust_testcase()`
