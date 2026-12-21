# 直接绑定和取消通知

这里由内核直接调用 `oslab_task_bind_completion`。各跑一对 C 和一对 Rust 父子任务。先回收子任务，再让父任务检查队列。子任务正常退出，状态为 23，父任务最后以 0 退出。

整组调用 `oslab_judge_lab_10_group_completion_testcase()`。只想调试一种语言的用户程序，也能用 `oslab_judge_lab_10_group_completion_c_testcase()` 或 `oslab_judge_lab_10_group_completion_rust_testcase()`。

## `mq.completion-reservation · MQ-07`　回收子任务以后再领通知

另建普通队列，伪造 `kind=2` 应得 `-22`。向已关联的队列发送，即使用空指针也返回 `-16`。子任务存活时和回收后，父任务都先试一次空指针接收，得 `-14`，再发仍得 `-16`。换用完整接收区，应取到一条来源为子任务、状态 23、原因 1 的通知。此后可在原队列里发出并收到 A。

- 全部　`oslab_judge_lab_10_case_mq_completion_reservation_testcase()`
- C　`oslab_judge_lab_10_case_mq_completion_reservation_c_testcase()`
- Rust　`oslab_judge_lab_10_case_mq_completion_reservation_rust_testcase()`

## `mq.completion-cancel · MQ-08`　父任务删了队列，子任务还要继续

子任务仍在运行时，父任务删除完成队列，在原槽新建队列，代次加一。等子任务退出并回收后，用旧号接收返回 `-43`，缓冲区不变。新队列能依次装下 0 到 15，第 17 条返回 `-11`。逐条读出这 16 条普通记录，没有混进旧通知。

- 全部　`oslab_judge_lab_10_case_mq_completion_cancel_testcase()`
- C　`oslab_judge_lab_10_case_mq_completion_cancel_c_testcase()`
- Rust　`oslab_judge_lab_10_case_mq_completion_cancel_rust_testcase()`
