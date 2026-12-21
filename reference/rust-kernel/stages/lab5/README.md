# 实验五　两个正常退出的程序

`hello` 和 `cat` 都运行到了 `exit`，一个返回 0，一个返回 2。光看退出值，能判断 ELF 有没有装好吗？

## 读三列结果

在本目录执行 `make build`、`make run`，找这几行。

```text
[hello] join=0 reason=1 status=0
usage: cat NAME
[cat] join=0 reason=1 status=2
```

两个 `join=0` 都说明内核取回了任务结果。`reason=1` 表示程序主动退出。`cat` 没拿到文件名，打印用法后选择了退出值 2。实验七会练习传参。等实验九有了文件，我们再试一次 `cat notes`。

## 从文件偏移到虚拟地址

从 [main.rs](src/main.rs) 里的 `hello` 出发，在 [kernel_api.rs](src/kernel_api.rs) 中找到 `oslab_task_create`。调用者把 ELF 缓冲区还给堆以后，用户程序的指令还在哪里？

沿着 [elf_loader.rs](src/elf_loader.rs) 的 `load` 找到 [elf_validate.rs](src/elf_validate.rs) 的 `parse`。选一个文件长度非零的 `PT_LOAD` 段。用 `p_filesz` 找到最后一个要从文件里复制的字节，再用 `p_memsz` 算出这个段在内存里占到哪里。两者之间的字节从哪里得到初值？

## 第一个程序退出以后

[task.rs](src/task.rs) 里只有一个任务槽。`hello` 退出时，槽里还留着什么？等 `join` 把结果取走，`cat` 就能用这个槽了。试着找出给 `cat` 分配新号码的那一行，再看看清空任务槽为什么不会把下一个号码一起清零。

用 `make judge` 选实验五。在 `elf.oom-rollback` 中，分别给装载器留下 1 页、0 页和 15 页。光是用户栈就要 16 页，哪次都不够。[对照新增代码](changes.patch)，看最后一轮分给程序的页、建页表的页，出了错各由谁归还。
