# 实验三　从用户态回到内核

[指导书的实验三](../../docs/lab-manual.pdf) 先在 S 态试时钟。打开中断前打印 `before: ticks=0`，第三次中断后应能打印 `after: ticks=3`。用 `make run` 观察，暂时不用选择测试。

等[实验四的私有页表](../lab4-memory/README.md)建好了，再测实验三的用户态往返。能把代码、用户栈和数据页放进独立的地址空间，再通过 `oslab_space_execute` 进入 U 态并返回后，就可以调用 `oslab_judge_lab_3_testcase()`。这 6 个用例和 `oslab_judge_lab_3_group_trap_testcase()` 相同，输入都是短程序，还用不到 ELF 装载器、调度器和文件系统。

## 回来以后看什么

- 先试 `oslab_judge_lab_3_case_trap_registers_testcase()`。未知调用只改 `a0`，其余通用寄存器的值要和进入内核前一样。
- 返回后卡住，试 `trap.sepc`。紧跟 `ecall` 的加法应该只执行一次，`t0` 从 290 变成 291。
- `trap.scause` 让程序读地址 0。这一次要结束程序。`trap.bad-syscall` 则要求把 `-38` 带回用户态，让程序接着算出 7。
- 单次能返回，再看连续三次调用和时钟打断长循环。时钟中断后还要回到原处，别把被打断的指令跳过去。

[任务书的实验三](../../docs/lab-requirements.pdf)列出了每个程序写下的标记。程序异常结束和内核未能启动程序，分别看执行结果里的 `reason` 和接口本身的返回值。

## 同一页里的代码和字符串

在 `artifacts/` 还会看到 `sdk-c.elf` 和 `sdk-rust.elf`。它们是两个另外的例子，调用用户库的 `write` 和 `exit`。这六个测试不要求能运行它们。等做到实验五，可以试着装入这两个文件，再用 `readelf -SW` 看哪一节放指令、哪一节放输出的字符串。内核装载时只需要程序头。
