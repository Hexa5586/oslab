# rm 成功时为什么没有输出

试着在同一个 shell 中连续删除两次 `notes`。先用 `editor notes` 新建文件，直接输入 `:q` 并回车就会留下一个空文件。

```text
oslab> rm notes
oslab> rm notes
rm: file not found
oslab>
```

第一次 `file_delete` 成功，程序以 0 退出。第二次内核返回 `-2`，程序写出提示，以 1 退出。两次 shell 都要取走完成通知，才能接着读命令。

[run](src/lib.rs) 只接受一个文件名。`argv[0]` 是程序名，所以 `argc` 应为 2。参数个数不对会打印 `usage: rm NAME` 并以 2 退出。名字必须有 1 至 48 个 ASCII 字节，开头是字母或数字，其后还可用点、下划线和短横线。路径和选项都不符合这个规则。

程序用 `no_std` 编写，直接借用参数栈里的名字。输出时遇到短写会继续，若输出失败，程序仍保留原来选好的退出值。

在本目录执行 `make all` 生成 `build/rm.elf`。工具链和选项见 [Rust 用户程序](../../README.md)。
