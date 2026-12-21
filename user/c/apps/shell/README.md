# 在 shell 里试三条命令

先用 `editor notes` 存一个只有 `Hi` 的文件。按 `i`，输入两个字母，按 Esc，输入 `:wq` 再回车。现在把 `notes` 放在命令开头。

```text
oslab> notes
shell: invalid ELF (-8)
oslab> rm notes
oslab> notes
shell: program not found (-2)
oslab> cat notes
cat: file not found
oslab> exit
```

前后两次执行 `notes` 都没有创建子任务。第一次能找到文件，装载时才发现那两个字节构不成 ELF。删除后连名字也找不到了。最后一条 `cat notes` 却启动成功了，找不到文件的是 `cat`。它以 1 退出，shell 取走通知后还能继续读命令。

## 顺着一次回车读代码

1. [main.c](main.c) 每次从 fd 0 读一个字节。回显也由 shell 完成，所以前台换成编辑器后，编辑器可以自己解释按键。Backspace 和 DEL 删除末尾字符。Tab、垂直制表和换页都显示为一个空格。
2. 收到 CR 或 LF 才提交。连续读到 CRLF 时只交一次。超过 4095 字节就读到行末再拒绝整行。没按回车就结束输入，最后一行不执行。
3. [parser.c](parser.c) 先检查一整行，再把空白换成 NUL。命令名和参数都借用行缓冲区。`exit` 单独使用才是内建命令。其余命令用空白分隔，不支持引号、变量、管道、重定向和后台任务。
4. `spawn` 根据程序名在 MiniFS 中找 ELF。失败时 shell 把返回值写在括号里。例如 `-12` 可能是物理页不足，也可能是任务槽用完了。
5. 启动成功后，前台输入交给子任务。shell 从自己的队列中接收完成记录，核对来源、原因、状态和其余字段。子任务发生用户异常时会看到 `shell: program stopped by a trap`。收到错误的记录时，shell 无法确认输入已经交还，就以 1 退出。

## 单独构建与自测

在本目录执行 `make all` 得到 `build/shell.elf`。工具链和输出目录见 [C 用户程序](../../README.md)。单独编译不会更换内核已装入的 MiniFS 镜像。

```sh
python3 -B -m unittest discover -s tests -v
```

这条命令在宿主上用管道传入按键，以几个约定的程序名模拟系统调用返回值。要看内核实际怎样交还 fd 0，在相应的内核工程运行实验十一的 shell 恢复测试。
