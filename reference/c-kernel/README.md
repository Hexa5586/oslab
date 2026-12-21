# C 参考内核

如果想知道一条 `write` 从哪里进内核、什么时候回到用户程序，先从下面四个文件读起。只想运行某一节的例子，可以打开[离线文档](docs/index.html)或[按实验找阶段](../README.md#只看当前实验怎样完成)。手工路线可对照[自己的工程](../../kernel/c-kernel/README.md)，全自动路线不要把参考资料放进模型能读的目录。

## 跟着 write 走一次

假设 `hello` 已装好，正要打印第一行。用户程序调用 `write(1, buffer, count)`。[用户库](../../user/c/lib/syscall/include/oslab/syscall.h)把调用号 64 放进 `a7`，把三个参数依次放进 `a0`、`a1`、`a2`，然后执行 `ecall`。

1. [trap.S](src/trap.S) 换到任务的内核栈，保存寄存器。找到 `x[10]` 对应的位置。现在里面是文件描述符 1，回到用户态前会变成什么？
2. [trap.c](src/trap.c) 的 `oslab_trap_dispatch` 检查陷入原因。普通 ELF 任务发来的系统调用走 `syscall`。这里给 `sepc` 加 4，返回时才不会再执行同一条 `ecall`。
3. [services.c](src/services.c) 的 `write_output` 先检查文件描述符，再检查全部 `count` 个字节是否可读。`buffer` 是用户虚拟地址。哪怕开头几个字节能读，也不能直接把它当内核指针交给串口。
4. [user_copy.c](src/user_copy.c) 里的 `user_copy_in` 把数据分批带回内核。每批都送给 `uart_write`。最后写回 `x[10]` 的是成功写出的字节数，出错时是负的错误码。汇编恢复现场，`sret` 回到用户程序。

试着把最后一个字节放在缺页处。若先输出了一半才发现后半段读不了，这条系统调用会在串口上留下什么？这就是复制前多走一遍页表的用处。

## 只运行一个实验

```sh
cd ~/oslab/reference/c-kernel/stages/lab5
make build && make run
```

这个版本在测试前先跑 `hello` 和不带参数的 `cat`。[实验五导读](stages/lab5/README.md)解释了为什么它们的退出值不一样。要看判定，用 `make judge` 选实验五。产物和每次启动的日志都在本阶段的 `build/` 下。

## 从开机一直用到 shell

```sh
cd ~/oslab/reference/c-kernel
make build && make judge
```

选全部。先看 [main.c](src/main.c) 中的 `oslab_main`。开头已经映射了设备寄存器，为什么等前十一个实验的测试都回来了才初始化键盘？键盘要占用普通页，而实验四开头要数清页池里所有的空闲页。等实验十二的测试也返回，内核才启动显示服务，挂载供 shell 使用的 MiniFS 镜像。

默认只用终端。想看实验十二的画面，可以在 Ubuntu 桌面用 `make judge display=1` 代替 `make judge`，或用 `make run display=1` 直接运行。调试同样可以用 `make debug display=1`。自动测试期间的命令由工具输入。

等 `OSLAB_INITIAL_TASK_READY` 后面的 `oslab> ` 出现。输入 `editor notes`，按 `i`，打几个字，按 Esc，再输入 `:wq` 并回车。接着试 `cat notes` 和 `rm notes`。选做实验还可以运行 `mgba pokemon.gba --frames 50`。最后输入 `exit` 关机。重启后，课程镜像会恢复到初始内容。

还可以在提示符后输入 `play`。实验十一、十二和完整参考内核会在测试结束后安装它。用 `play note hello kernel` 写张便签，再让 `cat play-note` 读回来。接通图形以后，试试 `play move`。按四次向右键走到金色格子，或按 Esc 回到 shell。

完整工程用 `/tmp/oslab/kernel.elf`，与学生工程和 [Rust 参考内核](../rust-kernel/README.md)共用。`make run` 和 `make judge` 都直接启动已有文件。改了代码、换工程或重启虚拟机后，先在当前工程构建。移动时可以把 `c-kernel/` 整个带走，课程资源仍放在 `~/oslab`。

## 想继续追哪一步

| 碰到的问题 | 先读什么 |
| --- | --- |
| 第一句 C 代码执行前，栈和页表从哪里来？ | [启动汇编](boot/start.S)、[框架声明](include/oslab/framework.h)、[平台地址](include/oslab/platform.h)、[固定堆](lib/heap/) |
| `oslab_space_execute` 运行完一段用户代码，怎么回到原来的调用处？ | [user_entry.c](src/user_entry.c) 的 `finish` 和 [raw_user.S](src/raw_user.S) 的 `oslab_raw_user_resume` |
| 装到一半没页了，谁收拾已经装好的段？ | [elf.c](src/elf.c) 的 `elf_load` 和 [memory.c](src/memory.c) 的 `space_destroy` |
| 让出处理器的任务，下一次从哪条指令接着跑？ | [task.c](src/task.c) 的 `switch_current` 和 [task_switch.S](src/task_switch.S) |
| 读文件和按文件名启动，在哪里分开？ | [minifs.c](src/minifs.c) 查目录，[services.c](src/services.c) 的 `spawn` 组织参数和完成通知。 |
| 子任务先退出，父任务为什么仍能收到通知？ | [mq.c](src/mq.c) 里的 `mq_reserve_completion`、`mq_complete_task` 和 `receive` |
| 画面从用户内存到设备，中间用到了哪些地址？ | [graphics.c](src/graphics.c)、[dma.c](src/dma.c)、[devices.c](src/devices.c) 和 [Virtio 库](lib/virtio/) |

[最后一份差异](stages/to-complete.patch)列出了从实验十二到完整内核的改动。实验四建好的页池映射一直用到了实验十二。驱动用高半区地址读写像素，设备拿到的是同一张页的物理地址。对照时以[功能规范](../../docs/spec.pdf)规定的行为为准。

想停在函数入口看寄存器，可以在构建后执行 `make debug`，另开一个终端进入同一目录执行 `make gdb`。在 `oslab_main` 处试 `info registers pc sp gp` 和 `x/8i $pc`。结束时依次输入 `detach`、`quit`，回第一个终端按 Ctrl+C。公开测试不需要调试器。
