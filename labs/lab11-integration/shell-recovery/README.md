# 实验十一　失败以后再读一行

用 `oslab_judge_lab_11_group_shell_recovery_testcase()` 连跑四项。第一条命令会出错。等提示符回来，再运行 `cat recovery-missing` 和 `exit`。第二条命令应该能启动 `cat`，由它报告 `cat: file not found`。

| 第一条命令 | shell 会看到什么 |
| --- | --- |
| `missing` | 找不到程序，`spawn` 返回 `-2` |
| `badelf` | 找到文件，装载失败，返回 `-8` |
| `rm recovery-missing` | 此时普通页已用尽，返回 `-12`。归还页后再跑 `cat` |
| `trapprobe probe` | 得到正的任务号，稍后收到原因 2、状态 `-1` 的完成通知 |

前三项都没有新任务。只有最后一项会执行非法指令并出现 `shell: program stopped by a trap`。若这一项卡住，可以只调用 `oslab_judge_lab_11_case_shell_recovery_task_trap_testcase()`，查子任务终止后有没有唤醒等待通知的 shell。
