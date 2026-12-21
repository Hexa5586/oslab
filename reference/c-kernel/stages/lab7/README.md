# 实验七　谁让 B 先算了一会儿

先把时钟关着，让 A 主动交出处理器。再去掉主动让出的机会。要让 B 在 A 算完之前得到处理器，现在得靠谁？

## 在串口记录里找三处交接

在本目录依次执行 `make build` 和 `make run`。[main.c](src/main.c) 先运行 `yield`，到 `timer_start` 才打开定时抢占。

1. `yield` 中，A 算完一段就主动让出。在 [task.c](src/task.c) 中看它怎样回到就绪队列。
2. `timer` 中，两边都在计算。先找到 B 的进度，再看 A 后来有没有继续。在 [task.c](src/task.c) 查一次时钟到期后，下一次中断设在什么时候。
3. `sleep` 中，A 要等满 200 毫秒，B 仍能运行。等 B 先算完，内核如何知道还要等多久？

## A 和 B 从哪儿知道自己的名字

[对照这个阶段的改动](changes.patch)。在 [argv_stack.c](src/argv_stack.c) 里，`stack_layout` 先算出各项在用户栈上的地址，`stack_write` 再把字符串写进去。选 `yield` 时，两个任务运行同一个 `services.elf`。A 的参数是 `services`、`yield`、`A`。B 只有最后一项改成了 `B`。如果两个任务都打印 A，先比较两次传入的最后一项，再去各自的栈上找 `argv[2]` 指向的字节。

## 自己按一次键

可以在自己的工程里单独试 `teaching_run("read")`。保留时钟和串口，执行 `make build` 和 `make run`。B 开始反复让出时按一下小写 `q`，不用回车。A 应当能在 B 结束以前读到 113。再跑一次，等 B 退出才按键，A 也应当能醒来。换回自动用例前记得取掉这个调用。

## 回到本阶段的测试

执行 `make judge` 选实验七。若读输入时停住，看看 [services.c](src/services.c) 怎样让读者先睡下。测试要等另一个任务退出才会送入 `q`。七项用例都通过后，再到 `lab4-abi` 补做用户指针检查。
