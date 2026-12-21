# 顺序、容量与等待者

每项都从没有活动队列的状态开始。任务用自己的数据页保存队列号和收发结果，内核在 `join` 之前读回它们。普通消息要比较全部 96 字节。若报告偏移 8 处不同，先查发送者。偏移 32 才是第一个载荷字节。

整组调用 `oslab_judge_lab_8_group_message_queue_testcase()`。只想调试一种语言的用户程序，也能用 `oslab_judge_lab_8_group_message_queue_c_testcase()` 或 `oslab_judge_lab_8_group_message_queue_rust_testcase()`。

## `mq.fifo · MQ-01`　依次收到四条消息

内核建一条队列。三个任务依次试着删除它，均应得 `-1`，随后各发一个字节 A、B、C。内核再发一条 64 字节的消息，内容从 0 排到 63。第四个任务应依次收到这四条，前三条的来源各是相应任务号，最后一条的来源为 0。

- 全部　`oslab_judge_lab_8_case_mq_fifo_testcase()`
- C　`oslab_judge_lab_8_case_mq_fifo_c_testcase()`
- Rust　`oslab_judge_lab_8_case_mq_fifo_rust_testcase()`

## `mq.capacity · MQ-02`　第 17 个队列和第 17 条消息

内核建好槽 0 到 14，用户取得槽 15。再建返回 `-28`。发满 0 到 15，再发返回 `-11`。此时发送空指针仍应得到 `-14`，伪造种类 2、长度 65 或尾部非零各得 `-22`。取走前 5 条，补发 16 到 20，又满了。余下应按 5 到 20 读出。删除再建，仍得槽 15，代次加一。

- 全部　`oslab_judge_lab_8_case_mq_capacity_testcase()`
- C　`oslab_judge_lab_8_case_mq_capacity_c_testcase()`
- Rust　`oslab_judge_lab_8_case_mq_capacity_rust_testcase()`

## `mq.competing-receivers · MQ-03`　谁先得到 A 都可以

两个任务先在空队列上接收，第三个任务再发 A 和 B。两个接收者各取一条，合起来恰好是 A 和 B，来源都是第三个任务。

- 全部　`oslab_judge_lab_8_case_mq_competing_receivers_testcase()`
- C　`oslab_judge_lab_8_case_mq_competing_receivers_c_testcase()`
- Rust　`oslab_judge_lab_8_case_mq_competing_receivers_rust_testcase()`

## `mq.bad-pointer · MQ-04`　最后八个字节会不会被改写

向空队列发送，指针依次取空、`UINT64_MAX` 和栈顶以下 8 字节，应得 `-14`、`-75`、`-14`。再依次发 A 到 E。接收时先试最高地址，再试空指针和栈顶以下 8 字节，分别返回 `-75`、`-14`、`-14`。栈顶的八个 `0x55` 应原样保留。换用完整接收区，头两条仍是 A 和 B。

- 全部　`oslab_judge_lab_8_case_mq_bad_pointer_testcase()`
- C　`oslab_judge_lab_8_case_mq_bad_pointer_c_testcase()`
- Rust　`oslab_judge_lab_8_case_mq_bad_pointer_rust_testcase()`

## `mq.delete-waiters · MQ-05`　旧队列删掉后立即复用这个槽

两个任务在空队列上接收。内核删除队列，立即在同一个槽建新队列，代次加一，放入 X 和 Y。两个接收者都应返回 `-43`，缓冲区不变。再用旧号发送、传空指针接收或删除，也都得 `-43`。

- 全部　`oslab_judge_lab_8_case_mq_delete_waiters_testcase()`
- C　`oslab_judge_lab_8_case_mq_delete_waiters_c_testcase()`
- Rust　`oslab_judge_lab_8_case_mq_delete_waiters_rust_testcase()`

## `mq.owner-exit · MQ-06`　所有者退出，暂缓回收

一个任务在空队列上接收，所有者以 0 退出。接收应返回 `-43`，原缓冲区不变。旧队列号已经失效。内核暂缓 `join`，试用退出者的任务号建队、发送和删除有效队列，均返回 `-22`，建队的输出清零。回收后仍不能以原任务号发送。

- 全部　`oslab_judge_lab_8_case_mq_owner_exit_testcase()`
- C　`oslab_judge_lab_8_case_mq_owner_exit_c_testcase()`
- Rust　`oslab_judge_lab_8_case_mq_owner_exit_rust_testcase()`
