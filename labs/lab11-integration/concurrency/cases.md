# 两个地址相同的变量

本组把实验七的抢占、睡眠和实验四的隔离放在一次运行里检查。需要能从 shell 启动前台程序。

整组调用 `oslab_judge_lab_11_group_concurrency_testcase()`。

## `scheduler.concurrent-isolation · CONCURRENT-01`　一个忙着计算，另一个睡醒了

输入 `concurrent-run`。C 启动 Rust，自己在一个没有系统调用的循环里计数。读到第一个非零计数后，测试让 Rust 开始打印 `ACTOR_0`、`ACTOR_1`、`ACTOR_2`，每两行之间睡眠 50 毫秒。看到 `ACTOR_1`，再看 C 的计数有没有增加。Rust 已经改写 `0x40000`，C 在同一地址仍应读到原值。此时才通知 C 停止计数。C 收到子任务唯一的正常退出通知后，给自己发一个 `!`，下一条应读到它。最后输入 `exit`。

- `oslab_judge_lab_11_case_scheduler_concurrent_isolation_testcase()`
