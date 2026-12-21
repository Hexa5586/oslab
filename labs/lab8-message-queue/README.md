# 实验八　消息队列

还没写等待和唤醒时，可以先测以下三项。把相应入口放进 `oslab_main`，重新构建，执行 `make judge` 并选这个用例。入口返回后照常关机。

| 先看什么 | 用例 | 入口 |
| --- | --- | --- |
| 三个任务和内核各发一条，第四个任务依次收到 | `mq.fifo` | `oslab_judge_lab_8_case_mq_fifo_testcase()` |
| 建满 16 条队列，在最后一条上连续收发，检查回绕 | `mq.capacity` | `oslab_judge_lab_8_case_mq_capacity_testcase()` |
| 接收区只剩 8 个可写字节，失败后换地址重试 | `mq.bad-pointer` | `oslab_judge_lab_8_case_mq_bad_pointer_testcase()` |

等接收者能睡下、醒来，再试两人竞争、删除队列和所有者退出。开始前收回示例程序用过的队列和任务。`oslab_judge_lab_8_testcase()` 运行六项，每项有 C 和 Rust 两种用户程序。内核用哪种语言都要运行这两种程序。

本实验只有消息队列这一组，`oslab_judge_lab_8_group_message_queue_testcase()` 也会执行上述六项。想先看一份较短的日志，可调用 `oslab_judge_lab_8_group_message_queue_c_testcase()` 或 `oslab_judge_lab_8_group_message_queue_rust_testcase()`，分别只跑 C 或 Rust 用户程序。换语言时不必重写内核。

收到的记录长 96 字节。偏移 8 开始是发送者编号，32 开始才是内容。失败时日志里的 `record_index` 和 `record_offset` 从 0 开始数。各项操作、预期结果和单语言入口见[任务书的实验八](../../docs/lab-requirements.pdf)。

完成通知留到实验十启动前台程序时再接。普通消息的种类由内核填 1，用户不能自行构造退出通知。
