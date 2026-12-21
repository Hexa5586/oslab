# 反复启动 2048 个子任务

同一个 shell 先后运行四个 C 父任务和四个 Rust 父任务，每个父任务启动 256 个子任务。2048 个子任务号都应是互不相同的正数。单独测一种语言时，共检查 1024 个。

例如，任务 17 退出后可以把任务表的第 3 个槽留给下一次启动。新任务可以叫 18，也可以叫 35。若它仍然叫 17，手里拿着旧号码的人就会查到另一个任务。

整组调用 `oslab_judge_lab_11_group_soak_testcase()`。

## `soak.exhaustion-rollback-and-recovery · SOAK-01`　内存耗尽后还能持续工作

在 shell 等待输入时取走普通页直到 `-12`，发送 `rm soak-missing`。`spawn` 应返回 `-12`，shell 报告资源不足，队列里没有多余的记录。归还页后运行全部八组。2048 条记录应齐全，各父任务能删除队列并正常退出 0。

- `oslab_judge_lab_11_case_soak_exhaustion_rollback_and_recovery_testcase()`

## `soak.repeated-c · SOAK-02`　四轮 C 程序

依次运行 `soak-c 0` 到 `soak-c 3`。每轮启动 256 个子任务，退出值从 0 到 7 循环。四轮合起来应收到 1024 条通知，任务号不重，各队列都能删除。shell 收到四条父任务的正常退出记录，状态都为 0。

- `oslab_judge_lab_11_case_soak_repeated_c_testcase()`

## `soak.repeated-rust · SOAK-03`　四轮 Rust 程序

依次运行 `soak-r 0` 到 `soak-r 3`。子任务退出值仍按 0 到 7 循环。核对四轮的 1024 个不同任务号和 1024 条通知，并确认四次队列删除成功，四个父任务都正常退出。

- `oslab_judge_lab_11_case_soak_repeated_rust_testcase()`

## `soak.missing-entry-recovery · SOAK-04`　长时间运行以后再打错一次命令

八组完成后输入 `soak-absent`，`spawn` 应返回 `-2`，shell 报告找不到程序。再输入 `cat soak-absent-file`，这次应有子任务，报告缺失文件，正常退出 1。两次都要恢复提示符。输入 `exit`，回收 shell，状态为 0。

- `oslab_judge_lab_11_case_soak_missing_entry_recovery_testcase()`

## `soak.same-run-resource-baseline · SOAK-05`　把正在运行的 shell 算在内

在 2048 次启动之前和之后，都让同一个 shell 和它的完成队列保留。分别实际申请页、队列和任务到上限，全部清理后比较，两次可用数量应相同且为正。最后再回收 shell，此时才要求能取到全部 40925 页。

- `oslab_judge_lab_11_case_soak_same_run_resource_baseline_testcase()`
