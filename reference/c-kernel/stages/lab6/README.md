# 实验六　让出处理器以后，那个字节还在吗

用户程序写入 90，主动让出处理器。内核这时可以做别的事。等程序再运行，会从头开始，还是接着读刚才写的字节？

## 一次运行看两个例子

在本目录执行 `make build`，然后 `make run`。先看 `heap` 的输出。它申请两页，写进两个数，再把页全部还掉。重新申请时，为什么又能数出 8192 个零字节？

在 [memory.c](src/memory.c) 里找到 `oslab_space_brk`。把堆尾从页边界往前移一个字节，再移回去，页数怎样变？若换成往后移一个字节呢？画出堆实际占用的半开区间就好算了。

## 在两行用户输出之间

接着是 `pause.elf`。观察这四行的顺序。

```text
[用户] 已写入一个字节，准备让出
[内核] 第一次 run_once 已返回
[用户] 继续运行，读回 90
[内核] join=0 reason=1 status=0
```

在 [main.c](src/main.c) 中，第二行是 `run_once` 返回后打印的。这时 `yield` 还没有回到用户程序。等 `join` 再让任务运行，才会出现第三行。

打开 [task.c](src/task.c)，把 `oslab_task_run_once` 和 `return_to_caller` 里调用 `oslab_task_switch` 的两行抄在一起。顺着 [task_switch.S](src/task_switch.S) 的 `sd ra` 和 `ld ra` 看，哪一次 `ret` 让内核打印了第二行？哪一次让用户程序继续？

[对照实验五](changes.patch)可以看到，内核仍然只需要一个任务槽。用 `make judge` 选实验六，留意 `brk.oom-rollback`。程序让出处理器后，内核才有机会把空闲页取到只剩一张，再让程序申请两张。
