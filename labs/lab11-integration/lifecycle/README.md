# 实验十一　谁先结束，谁还在等

父任务和内核有两条路可以得知子任务退出。内核可以在子任务还活着时调用 `join`。父任务用 `mq_recv` 取走完成通知，可能要晚得多。试 `oslab_judge_lab_11_case_lifecycle_repeated_spawn_testcase()` 时，留意第八次。子任务先以 7 退出，父任务后接收，这次也只能有一条通知。

如果正常退出和用户异常相邻时才出错，单跑 `oslab_judge_lab_11_case_lifecycle_early_exit_testcase()`。每种语言都要试正常在前、异常在前和晚接收。异常的原因是 2，状态是 `-1`，别把上一次正常退出的值又带进来。

还有两个看似相近的时刻值得分开看。

| 子任务已经阻塞在 `read` 中 | 谁读下一个字节 | 入口 |
| --- | --- | --- |
| 父任务删除完成队列，自己还在 | 子任务这次读得 `-9`，父任务读到 `x` | `oslab_judge_lab_11_case_lifecycle_delete_cancel_testcase()` |
| 父任务自己退出 | 子任务继续等，最后读到 `k` | `oslab_judge_lab_11_case_lifecycle_owner_exit_testcase()` |

两种情况下，旧通知都不能进到重建的队列。用 `oslab_judge_lab_11_case_lifecycle_resource_baseline_testcase()` 比较回收后还能申请多少页、任务和队列。`oslab_judge_lab_11_group_lifecycle_testcase()` 一次检查这五项。
