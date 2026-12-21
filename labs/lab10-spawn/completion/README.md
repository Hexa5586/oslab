# 实验十　子任务结束以后

先用 `oslab_task_bind_completion` 把所有者、空队列和就绪子任务关联起来。这两项都从内核直接创建任务，能在接通按名称启动程序以前单独试。

| 用例 | 要回答的问题 | 入口 |
| --- | --- | --- |
| `mq.completion-reservation` | 子任务已经回收，父任务上次给的地址又不可写，改用正确地址还能读到状态 23 吗？ | `oslab_judge_lab_10_case_mq_completion_reservation_testcase()` |
| `mq.completion-cancel` | 删除完成队列后，子任务能否继续退出，新队列还能放下 16 条普通消息吗？ | `oslab_judge_lab_10_case_mq_completion_cancel_testcase()` |

用 `oslab_judge_lab_10_group_completion_testcase()` 一次跑完两项。每项分别运行一对 C 和一对 Rust 用户程序。要单独看其中一种，可调用 `oslab_judge_lab_10_group_completion_c_testcase()` 或 `oslab_judge_lab_10_group_completion_rust_testcase()`。

内核从 `join` 得到子任务的退出值，父任务用 `mq_recv` 领取完成记录。只要前台关联还在，取走记录以前不能向该队列发送普通消息。检查先后次序的例子见[任务书的实验十](../../../docs/lab-requirements.pdf)。
