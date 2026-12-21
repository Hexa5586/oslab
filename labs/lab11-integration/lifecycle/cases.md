# 先退出和先等待

C 和 Rust 父子程序各跑一遍。对正常退出的子任务，内核趁它还活着就开始 `join`，核对退出值。异常终止的子任务由内核自动回收。父任务另从队列收通知，核对来源、状态、原因和零字段。每次结束后，测量还能分出多少物理页、队列和任务槽。

整组调用 `oslab_judge_lab_11_group_lifecycle_testcase()`。

## `lifecycle.repeated-spawn · LIFECYCLE-01`　连续启动九次

子任务依次以 0、1、2、3、4、5、6、7、23 退出。退出值为 7 的第八次先结束再接收，其余八次先让父任务开始接收。九个正任务号互不相同，每条 96 字节通知恰好一次，原因都为 1。回收后不能再借到子任务的空间。

- lifecycle-c-repeat、lifecycle-r-repeat　`oslab_judge_lab_11_case_lifecycle_repeated_spawn_testcase()`

## `lifecycle.early-exit · LIFECYCLE-02`　子任务已经结束，父任务才开始收信

每种语言试三种情况。单独运行时先退出 7。连续两次启动时，一轮先正常退出 0、后执行非法指令，另一轮颠倒次序。每次等子任务回收后才接收。正常通知分别为 7 或 0、原因 1，异常通知为 `-1`、原因 2。收到异常通知后，仍可用原队列接收下一条正常通知。

- `oslab_judge_lab_11_case_lifecycle_early_exit_testcase()`

## `lifecycle.delete-cancel · LIFECYCLE-03`　等待输入时队列被删除

子任务正在等输入，父任务删除队列。尚未送字符，原读取就应返回 `-9`，目标字节仍是 `0xa5`。旧队列号接收返回 `-43`，96 字节目的区不变。用同一槽重建队列，代次应变化。送入 `x`，父任务读到这一个字节。子任务再读仍返回 `-9`，目标保持原样。让它继续计算到退出 23，新队列只收到随后发来的 `DATA`。

- lifecycle-c-delete、lifecycle-r-delete　`oslab_judge_lab_11_case_lifecycle_delete_cancel_testcase()`

## `lifecycle.owner-exit · LIFECYCLE-04`　父任务先退出，前台输入留给谁

确认父任务已结束并回收。让另一个会主动让出的任务运行，子任务开始读输入后再调度 8 轮，不送字符。读取应仍在等待，目标保持 `0xa5`。送入 `k`，读取返回 1，字节是 107。同伴退出 120 并回收。旧队列失效，替代队列的代次不同。子任务继续到退出 23，新队列只能收到 `DATA`。

- `oslab_judge_lab_11_case_lifecycle_owner_exit_testcase()`

## `lifecycle.resource-baseline · LIFECYCLE-05`　退出后还可创建多少对象

分别在重复启动、删除队列、所有者退出三种情况下，实际申请页、队列和任务直到达到上限，再全部归还。前后容量应相等且为正，队列共 16 个槽。任务数量按当次结果比较。如果用于记下任务号的空间不足，该轮记录无效。

- `oslab_judge_lab_11_case_lifecycle_resource_baseline_testcase()`
