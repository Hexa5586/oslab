# 六段短程序

每项创建一个新空间。在 `0x10000` 映射可读写用户页，写入代码后撤销映射，用同一物理页改映为可读、可执行。栈页和数据页从 `0x20000`、`0x30000` 开始，均可读写。数据页初值每位都是 1。以 `sp=0x21000` 进入程序。每次 `execute` 都应返回 0，读回 4096 字节数据后销毁空间。除读地址 0 的用例外，各程序均应正常退出。

整组调用 `oslab_judge_lab_3_group_trap_testcase()`。 本组每项开始后限时 90 秒。

## `trap.registers · TRAP-01`　逐个核对寄存器

`registers.bin` 给 `x1` 到 `x31` 各写入 4096 加寄存器编号，另设 `sp=0x20ff0`、`a7=0x7fffffff`、`t6=0x30000`。执行一次未知调用后保存这 31 个值。只有 `a0` 变成 `-38`。退出值为 37。

- `oslab_judge_lab_3_case_trap_registers_testcase()`

## `trap.sepc · TRAP-02`　紧挨着调用的加法恰好执行一次

`next.bin` 让 `t0` 从 290 开始，未知调用的下一条就是 `addi t0, t0, 1`。数据页前两项应为 `-38` 和 291，退出值为 37。若加错了返回地址，可能重复陷入，也可能少算一次。

- `oslab_judge_lab_3_case_trap_sepc_testcase()`

## `trap.scause · TRAP-03`　读到未映射的地址就停下

`fault.bin` 先把第一个 64 位数写成 1，随后读地址 0，下一条想把第二个数清零。应得到 `reason=2` 和 `status=-14`。第一个数是 1，第二个数仍是 `UINT64_MAX`。

- `oslab_judge_lab_3_case_trap_scause_testcase()`

## `trap.bad-syscall · TRAP-04`　未知调用的返回值还能参与运算

`unknown.bin` 以 `a7=7` 发起调用，保存返回值，再给它加 45 并退出。保存的值应为 `-38`，所以退出值恰好是 7。

- `oslab_judge_lab_3_case_trap_bad_syscall_testcase()`

## `trap.continuous · TRAP-05`　连续三次进出内核

`continuous.bin` 依次使用调用号 `0x7fffffff`、`0x80000000`、`0x80000001`。三个结果都应为 `-38`，每次返回后写下的标记依次是 1、2、3。最后退出值为 `0x1234`。

- `oslab_judge_lab_3_case_trap_continuous_testcase()`

## `trap.s-timer · TRAP-06`　被时钟打断后把两千万次循环做完

启用 STIE，设定 10000 个时钟周期后的期限，运行 `timer.bin`。设置成功，返回时已过期限，`sip.STIP` 为 0，`sie` 的 STIE 掩码值仍为 32。`t0` 应减到 0，`t1`、`t2` 都是 20000000，`s0`、`a1` 分别保留 `0x12345`、`0x23456`。退出值为 0。

- `oslab_judge_lab_3_case_trap_s_timer_testcase()`
