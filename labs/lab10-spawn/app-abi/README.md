# 实验十　一个字节和三个参数

先试 `oslab_judge_lab_10_case_app_abi_foreground_byte_testcase()`。程序已经装入，只需要把输入交给它。它会先读一次不存在的描述符 3，再从 fd 0 读出 `X` 写回去。若输出有两个 `X`，看看内核在读键盘时是否也做了回显。末尾不应多出换行。

写好 `spawn` 以后再试 `oslab_judge_lab_10_case_app_abi_argv_completion_testcase()`。父任务先传错误的参数，然后用原队列启动一次。成功时，子任务入口有三个参数。

| 位置 | 内容 |
| --- | --- |
| `argv[0]` | 程序名 |
| `argv[1]` | `alpha` |
| `argv[2]` | `two words`，中间的空格保留 |
| `argv[3]` | 空指针 |

这里由父程序直接填写参数表。C 子程序以 37 退出，Rust 子程序以 41 退出。用 `oslab_judge_lab_10_group_app_abi_testcase()` 一起检查这两项。每个错误参数对应的返回值见[任务书的实验十](../../../docs/lab-requirements.pdf)。
