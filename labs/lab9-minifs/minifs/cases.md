# 用户程序读写文件

每项都从自己的镜像取出 `workload.elf`，不带参数运行。除 `capacity` 外都有 8 个槽，每槽 102400 字节。起初 `seed` 里有 `abc`。各步返回值和字节都相符，程序正常退出，`join` 应取得 `reason=1`、`status=0` 并收回任务。

整组调用 `oslab_judge_lab_9_group_minifs_testcase()`。

## `create-delete · FILE-01`　删除以后再用同一个名字

创建 `new`、重复创建、读空文件、删除、再读、重新创建，依次返回 0、`-17`、0、0、`-2`、0。`seed` 仍是 `abc`。

- `oslab_judge_lab_9_case_create_delete_testcase()`

## `capacity · FILE-02`　还有一个空的大槽

共 9 个槽。普通槽容量是 81920 字节，0、1 号已用，2 号是两倍大的空槽。依次创建 `a` 到 `f`，应占用 3 至 8 号。再建 `g` 返回 `-28`，前六个仍能读。删 `d` 后 `g` 应用 6 号槽，再读 `d` 返回 `-2`。`seed` 不变。

- `oslab_judge_lab_9_case_capacity_testcase()`

## `overwrite · FILE-03`　缩短到零字节

先读 `seed`，以 `xyz` 覆盖后再读，最后以空内容覆盖后再读。依次得到 3 字节的 `abc`、3 字节的 `xyz` 和 0 字节。

- `oslab_judge_lab_9_case_overwrite_testcase()`

## `short-read · FILE-04`　缓冲区差一个字节

把输出区先填为 `0x5a`，只给 2 字节容量来读 `seed`。应返回 `-90`，输出区不变。改用 3 字节容量，仍可读到 `abc`。

- `oslab_judge_lab_9_case_short_read_testcase()`

## `bad-read-pointer · FILE-05`　读取时只检查实际要写的字节

把 `seed` 读到 `0x1000` 或 `0x3ffffefffe`，都应返回 `-14`。后一次有两字节可写，仍须保留原来的 `5a 5a`。起点退到 `0x3ffffefffd`，容量传 4，实际只写三个字节，应读到 `abc` 并返回 3。

- `oslab_judge_lab_9_case_bad_read_pointer_testcase()`

## `bad-write-pointer · FILE-06`　最后一个源字节不可读

从 `0x1000` 取 3 字节覆盖 `seed`，应返回 `-14`。再从 `0x3ffffefffe` 开始，前两字节 `xy` 可读，第三字节越过栈顶，仍返回 `-14`。每次失败后都要能读到完整的 `abc`。

- `oslab_judge_lab_9_case_bad_write_pointer_testcase()`

## `oversized-write · FILE-07`　长度和地址同时出错

从 `0x1000` 向 `seed` 写 102401 字节。先发现超过槽容量，返回 `-27`，文件仍是 `abc`。

- `oslab_judge_lab_9_case_oversized_write_testcase()`

## `bad-names · FILE-08`　按字节数检查名字

创建空名、创建 8 字节的 `bad/name`、以长度 49 传入 `missing`，依次返回 `-22`、`-22`、`-36`。用长度 7 删除 `missing`，返回 `-2`。再创建 `0123456789abcdef0123456789abcdef0123456789AB._-Z` 和它的前 47 字节，删短名后长名仍可读，最后删除长名。`seed` 不变。

- `oslab_judge_lab_9_case_bad_names_testcase()`
