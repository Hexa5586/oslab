# 失败后能否运行下一条命令

每项先试一条会出错的命令。前三项由 shell 报告启动失败，括号里应分别是 `-2`、`-8` 和 `-12`。第四项要等子任务运行后才会出错。等提示符回来，输入 `cat recovery-missing` 和 `exit`。这时 `cat` 应报告文件不存在，以 1 退出。shell 最后退出 0。

整组调用 `oslab_judge_lab_11_group_shell_recovery_testcase()`。

## `shell.recovery.missing-file · SHELL-RECOVERY-01`　程序名不存在

输入 `missing`。名称查找失败，`spawn` 返回 `-2`。shell 报错后直接显示提示符。

- `oslab_judge_lab_11_case_shell_recovery_missing_file_testcase()`

## `shell.recovery.bad-elf · SHELL-RECOVERY-02`　文件存在，内容不是程序

输入 `badelf`。该文件内容为 `shell-recovery-invalid-ELF`，装载应返回 `-8`，不能建出任务。

- `oslab_judge_lab_11_case_shell_recovery_bad_elf_testcase()`

## `shell.recovery.memory-exhaustion · SHELL-RECOVERY-03`　启动时一页也不剩

先取走全部空闲普通页，再输入 `rm recovery-missing`。创建任务因内存不足返回 `-12`，不能占住完成队列。归还物理页后，下一条命令应能运行。

- `oslab_judge_lab_11_case_shell_recovery_memory_exhaustion_testcase()`

## `shell.recovery.task-trap · SHELL-RECOVERY-04`　子任务遇到非法指令

运行 `trapprobe probe`。子任务执行了非法指令。shell 应取走状态 `-1`、原因 2 的通知，显示 `shell: program stopped by a trap`，再读下一条命令。

- `oslab_judge_lab_11_case_shell_recovery_task_trap_testcase()`
