# 外部函数和堆对象

在通常的启动流程中，工程已经完成链接，堆也已就绪。每项堆测试会单独准备对象，用完归还。

整组调用 `oslab_judge_lab_2_group_practice_testcase()`。 本组每项开始后限时 60 秒。

## `interfaces.direct`　跨文件传一个整数（自检）

将 `7` 传给 `oslab_linking_external_add`，应得到 `12`。

- `oslab_judge_lab_2_case_interfaces_direct_testcase()`

## `interfaces.callback`　让外部函数调回来（自检）

把 `7` 和乘 3 的函数传给 `oslab_linking_external_callback`。回调只执行一次，收到 `8` 并返回 `24`，最外层得到 `26`。

- `oslab_judge_lab_2_case_interfaces_callback_testcase()`

## `interfaces.resource-boundaries`　辨认资源的最后一个字节（自检）

从链接符号取出 ramdisk、API 和用户 ELF 各区的 `start`、`used_end`、`end`，三者应依次不减。ramdisk 偏移 8 处应读到 MiniFS 版本低字节 `2`。从 `used_end` 起可取空切片，不能再读一个字节。偏移 `SIZE_MAX` 也要拒绝。外部加法函数应落在 API 区的有效部分。

- `oslab_judge_lab_2_case_interfaces_resource_boundaries_testcase()`

## `heap.allocate-read`　写满三个大小不同的对象（自检）

总容量应为 16777216 字节。按大小和对齐参数 `(97,0)`、`(193,64)`、`(4097,4096)` 分配，检查实际对齐分别为 16、64、4096 字节。三块都在堆内，互不重叠，写入的不同字节能全部读回。

- `oslab_judge_lab_2_case_heap_allocate_read_testcase()`

## `heap.invalid-preserve`　拒绝坏请求后原数据还在（自检）

保留上述三个对象，另试 `(0,16)`、`(16,8)`、`(16,24)`、`(16,8192)`、`(SIZE_MAX,16)`，都应得到空指针。执行 `free(NULL)` 后，三个对象内容仍完整。

- `oslab_judge_lab_2_case_heap_invalid_preserve_testcase()`

## `heap.exhaust-preserve`　分配到确实没有空间（自检）

保留三个小对象，以 4096 字节对齐逐块申请并写满 1 MiB，最多持有 16 块。至少有一块成功，随后应实际耗尽，再试仍失败。每个在用对象的地址范围和内容都应保持正确。

- `oslab_judge_lab_2_case_heap_exhaust_preserve_testcase()`

## `heap.release-reuse`　腾出一块，再全部归还（自检）

耗尽后先释放一块 1 MiB 的对象，应能再分配同样大小，其他内容不变。全部释放后，按原来的大小和数量重建所有对象，逐一写满读回。总容量仍是 16 MiB。

- `oslab_judge_lab_2_case_heap_release_reuse_testcase()`

## `heap.restore-sie`　分配前后中断开关一致（自检）

暂时屏蔽中断源，分别在 `sstatus.SIE` 为 0 和 1 时查询容量、尝试成功和失败的分配、释放空指针和正常对象。每次返回都应保留原来的 SIE，最后恢复控制寄存器。

- `oslab_judge_lab_2_case_heap_restore_sie_testcase()`
