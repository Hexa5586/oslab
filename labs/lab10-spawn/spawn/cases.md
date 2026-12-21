# 用同一队列再启动一次

每项让同语言的父子程序运行，C 和 Rust 各一轮。正常完成记录中的来源要等于 `spawn` 返回的任务号，原因是 1，未用字段全为零。`n` 表示一条只有一个字节的普通消息。

整组调用 `oslab_judge_lab_10_group_spawn_testcase()`。

## `spawn.multi-argv · SPAWN-01`　第 32 个参数和第 4096 个字节

先传 `alpha`、`two words` 和空串。子程序应收到含程序名的 4 项，以 23 退出。父任务取走通知，发出并收回 `n`。再用原队列试 33 项共 4096 字节，接着试 32 项共 4097 字节，两次都应得 `-7`。最后传 32 项共 4096 字节，除了程序名，有 16 项以“中”开头，另 15 项为空串。调用返回后父任务改写原缓冲区。子任务应读到原来的内容和表尾的空指针，以 32 退出。

- c、rust　`oslab_judge_lab_10_case_spawn_multi_argv_testcase()`

## `spawn.queue-owner · SPAWN-02`　借父任务的队列启动

父任务建了两条队列，用主队列等通知。子任务从 `argv[1]` 读出备用队列号，试用它启动另一个程序，应返回 `-1`。父任务收到通知后，两条队列都能收发 `n`。

- c、rust　`oslab_judge_lab_10_case_spawn_queue_owner_testcase()`

## `spawn.queue-empty · SPAWN-03`　队列里还有一条消息

先把 `n` 发到主队列，再用它发起 `spawn`，应返回 `-16`。原来的 `n` 仍能完整取出。

- c、rust　`oslab_judge_lab_10_case_spawn_queue_empty_testcase()`

## `spawn.queue-unbound · SPAWN-04`　换一条队列也不能重复启动

第一个子任务的关联还在时，父任务分别用原队列和备用队列再次启动。两次都返回 `-16`，原来的子任务和通知保持有效。

- c、rust　`oslab_judge_lab_10_case_spawn_queue_unbound_testcase()`

## `spawn.reserved-send · SPAWN-05`　等通知期间发普通消息

队列已经留给子任务的完成记录，此时发送 `n` 应返回 `-16`。取走通知以后，再试一次就能收发 `n`。

- c、rust　`oslab_judge_lab_10_case_spawn_reserved_send_testcase()`

## `spawn.repeated-foreground · SPAWN-06`　把前台交出去两次

依次启动两个子任务，每次取走一条完成通知。任务号应为不同的正数。随后收发 `n`，不能多出一条旧通知。

- c、rust　`oslab_judge_lab_10_case_spawn_repeated_foreground_testcase()`
