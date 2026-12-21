# 实验三　下一条指令在哪里

同样从 U 态回到内核，遇到未知系统调用、时钟中断和 `exit`，三次返回该把 `sepc` 设成什么？

## 第一次进入用户态

[上一阶段](changes.patch)已经建好了私有页表。那时我们用内核函数读用户地址。这次让处理器从用户页取指，沿三处源码走一遍。

1. [memory_api.rs](src/memory_api.rs) 中的 `oslab_space_execute` 接受已经建好的地址空间、入口和栈顶。[user_entry.rs](src/user_entry.rs) 的 `execute_root` 另备一段内核栈，供从 U 态陷入时使用。
2. [raw_user.S](src/raw_user.S) 保存内核调用者的现场，换页表，准备用户栈，执行 `sret`。
3. 陷入后，[trap.S](src/trap.S) 把寄存器存进陷阱帧。跟着 [trap.rs](src/trap.rs) 找到 [user_entry.rs](src/user_entry.rs) 中的 `handle`，看它怎样改这份现场。

## 三种去向

- 遇到未知的系统调用，把 `-38` 写进 `a0`。`sepc` 加 4，跨过这条 `ecall`。如果漏了这一步，会发生什么？
- 收到时钟中断，解除本次定时，保持 `sepc` 原值。被打断的计算还要继续。
- 收到 `exit`，`finish` 换回原页表，把返回点改成 `oslab_raw_user_resume`。这次要接着执行的是调用者的内核代码。

在本目录执行 `make build`，再用 `make judge` 选实验三。六项都完成后，回到 `lab4`，把物理页和 Sv39 两组用例一起跑。
