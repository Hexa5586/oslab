# 程序入口和标准输入

两项分别用 C、Rust 用户程序运行。只想检查读写时可以单独跑第二项，它直接装入 ELF，不需要文件系统或完成队列。

整组调用 `oslab_judge_lab_10_group_app_abi_testcase()`。 本组每项开始后限时 120 秒。

## `app-abi.argv-completion · APP-ABI-02`　改正参数后再试一次

父任务写描述符 3 得 `-9`，启动或读取缺失文件得 `-2`。让 `argc` 为 0、仅有程序名却传入参数表、保留字段非零、只传“中”的前两个字节、参数中含零字节，这五次启动都应得 `-22`。单项长 256 字节得 `-36`。描述符跨过栈顶、它指向的字符串跨过栈顶，各得 `-14`。地址加长度溢出得 `-75`。还用原队列，改传 `alpha` 和 `two words`，子程序应收到含程序名的 3 项，`argv[3]` 是空指针。C 以 37 退出，Rust 以 41 退出。父任务核对通知，删掉队列，以 0 退出。

- c、rust　`oslab_judge_lab_10_case_app_abi_argv_completion_testcase()`

## `app-abi.foreground-byte · APP-ABI-03`　只回显一个 X

以 `argc=1` 运行前台程序。读描述符 3 返回 `-9`。测试送入 `X`，程序从标准输入读 1 字节，写 1 字节。检查的输出恰好是 `0x58`，末尾没有换行。程序以 0 退出。

- c、rust　`oslab_judge_lab_10_case_app_abi_foreground_byte_testcase()`
