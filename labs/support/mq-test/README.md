# 消息测试怎样安排收发顺序

实验八调用前六个用例，实验十的 `completion` 组调用最后两个。每一轮使用一个 C 或 Rust 的无参 ELF。每个任务都有自己的数据页，用户程序通过系统调用收发，内核从数据页读回返回值和完整的接收记录。

- `input/work.h` 和 `input/rust_actor.rs` 定义相同的布局。`build.py` 从各自 ELF 的符号表取 `oslab_mq_work` 的用户地址。
- 在新任务第一次调度以前，测试入口调用 `oslab_space_copy_out`，写入它要做的操作、队列号和参数。需要暂停的程序反复让出，直到收到 `release`。
- `phase=1` 只表示走到了接收或让出的地方。它写入以后随时可能遇到抢占。是否完成接收，还得看返回值和整条 96 字节的记录。
- `oslab_task_run` 返回后，先通过 `oslab_space_copy_in` 读取结果，再调用 `oslab_task_join`。子任务的完成通知要独立保存，因此实验十特意先回收子任务，再让父任务接收。

[driver.h](driver.h) 按字节比较两条接收记录。返回 `-1` 表示 96 个字节全相同，返回非负数表示第一个不同的字节在记录里的偏移。此时 `record_index` 指出第几条，`record_offset` 给出偏移，`expected_byte` 和 `actual_byte` 给出两个字节。如果总在同一个偏移出错，先查这里是哪个字段，再对照两边的宽度和对齐。每个用例各跑一遍 C 和 Rust 用户程序，返回值按有符号整数解释。

[实验八](../../lab8-message-queue/)和[实验十](../../lab10-spawn/completion/)各有自己的入口。用例名称、检查项和分值在 [catalog.toml](../../catalog.toml) 中维护。改完输入程序或公开检查后，在课程根目录运行 `make assets`。
