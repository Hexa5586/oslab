# Rust 参考内核

熟悉 C 的同学可以先挑一段两种语言里都有的代码，看看它们分别在哪儿检查参数、保存结果。比如页表映射到一半，分配下一张页表失败了，前一张页表谁来还？

手工路线可以对照[自己的工程](../../kernel/rust-kernel/README.md)和 [C 参考内核](../c-kernel/README.md)。全自动路线要把两套参考及其衍生资料排除在工作区和模型输入之外。要查某个阶段的实现，可以打开[离线文档](docs/index.html)，也可以直接读[各阶段导读](../README.md#只看当前实验怎样完成)。

## 先读懂一个问号

在 [sv39.rs](src/sv39.rs) 里找到 `Space` 的 `map_leaf`。读到下面这行时，先想想分配失败会回到哪里。

```rust
let child = alloc_table()?;
```

`alloc_table` 返回 `Result`。成功时从 `Ok` 里取出物理地址，放进 `child`。失败时 `?` 让当前函数或闭包提前返回错误。这里外面还有一层 `(|| { ... })()`，也就是定义了一个小函数并立即调用。出错只会先结束这个小函数，`map_leaf` 还能拿到 `result`。

往下看 `result.is_err()`。`made` 记下了本次新建的表，每项都包含父表、父表中的位置和子表地址。出错时从最后一项往回拆。普通页归谁由内核记录，局部变量离开作用域并不会替我们撤销页表项。

| 读到的写法 | 在这里是什么意思 |
| --- | --- |
| `impl Space` 和 `&mut self` | 把操作写在类型下面。这次调用独占借用当前地址空间，可以修改它。 |
| `usize`、`[usize; 32]` | 本机目标是 RV64，`usize` 宽 64 位。后者是 32 个这样的整数，正好用来存通用寄存器。 |
| `Result<Option<usize>, Error>` | [物理页分配](src/physical_pages.rs)成功拿到页是 `Ok(Some(pa))`，页用完是 `Ok(None)`，连续分配的参数有错则是 `Err(...)`。 |
| `&[u8]` | 带长度的一段只读字节。[解析 ELF](src/elf_validate.rs)时，里面的零字节也是文件内容。 |
| `Box` 和 `Vec` | 前者持有一个堆对象，后者持有可变长数组。把已装好的程序移交任务，连同里面的地址空间一起移交。 |
| `POOL.with(...)` | [页分配练习](stages/lab4-pages/src/physical_pages.rs)用 [`KernelCell`](lib/runtime/src/state.rs) 保存全局状态。借用只持续到闭包返回。先更新记录，再切换任务。 |
| `with_owned` 的最后一个参数 | 把操作一页内存的函数交给[页分配器](src/physical_pages.rs)。高地址映射一直保留，闭包里的借用却只到函数返回为止。 |
| `extern "C"`、`#[unsafe(no_mangle)]`、`#[repr(C)]` | 依次看调用约定、导出的符号名和类型布局。和汇编或 C 交接时，还要看 `unsafe` 操作要求哪些地址有效。 |

可以从 [memory_api.rs](src/memory_api.rs) 中的 `oslab_space_map` 往里读。这里把句柄转成 `&mut Space`，交给 [sv39.rs](src/sv39.rs) 的 `map_user_page`。到 `map_leaf` 时，就回到了开头那条带问号的语句。

## 从 Rust 的 hello 跟一次 write

```sh
cd ~/oslab/reference/rust-kernel/stages/lab5
make build && make run
```

先找 `Hello, world! 来自 Rust 用户程序`。[这份 hello](../../labs/support/teaching/rust/main.rs) 用 `write` 送出问候语，核对返回的字节数，再调用 `exit`。要看这一章的判定，执行 `make judge` 选实验五。阶段代码和运行记录分别在本目录的 `src/`、`build/` 里。

在实验五里，[user_entry.rs](stages/lab5/src/user_entry.rs) 收到 `ecall`，交给 [task.rs](stages/lab5/src/task.rs) 的 `write`。到实验七，任务还要等着读输入，我们把读写放到了一起。下面沿着完整内核走一遍。

1. [Rust 用户库](../../user/rust/lib/syscall/src/lib.rs)把 `write` 的调用号 64 放进 `a7`，三个参数放进 `a0` 到 `a2`，执行 `ecall`。
2. [trap.S](src/trap.S) 换到任务的内核栈，把寄存器存进 `TrapFrame`。[trap.rs](src/trap.rs) 判断原因，普通 ELF 任务的系统调用交给 [syscall.rs](src/syscall.rs) 的 `dispatch`。
3. `frame.x[17]` 就是保存下来的 `a7`。`dispatch` 把 `sepc` 加 4，然后调用 [stdio.rs](src/stdio.rs) 的 `write`。[user_copy.rs](src/user_copy.rs) 先检查整段用户地址是否可读，再分批复制，最后送到 [uart.rs](src/uart.rs)。
4. `write` 返回的 `Result` 到了 `dispatch` 才变成字节数或负的错误码，写进 `frame.x[10]`。汇编把它恢复到 `a0`。程序在 `sret` 之后，从 `ecall` 的下一条指令继续。

如果跟踪的是实验三的 `oslab_space_execute`，会在 [user_entry.rs](src/user_entry.rs) 里遇到另一种返回。`finish` 和 [raw_user.S](src/raw_user.S) 中的 `oslab_raw_user_resume` 把执行权交给原来的内核调用者。

## 从开机读到第一条命令

```sh
cd ~/oslab/reference/rust-kernel
make build && make judge
```

选全部。[course_run.rs](src/course_run.rs) 列出了开机顺序。在实验四检查空闲页数以前，键盘还没有占用普通页。实验十二的测试也返回后，[resources.rs](src/resources.rs) 才挂载交互用的 MiniFS 镜像。默认只用终端。想看实验十二的画面，可以在 Ubuntu 桌面用 `make judge display=1` 代替 `make judge`，或用 `make run display=1` 直接运行。调试同样可以用 `make debug display=1`。自动测试期间的命令由工具输入。

等 `OSLAB_INITIAL_TASK_READY` 之后的 `oslab> ` 出现，可以输入 `editor notes`，按 `i` 打几个字，按 Esc，输入 `:wq` 并回车。再试 `cat notes`。最后输入 `exit` 关机。

还可以在提示符后输入 `play`。实验十一、十二和完整参考内核会在测试结束后安装它。用 `play note hello kernel` 写张便签，再让 `cat play-note` 读回来。接通图形以后，试试 `play move`。按四次向右键走到金色格子，或按 Esc 回到 shell。

| 再往下查什么 | 可以从这里开始 |
| --- | --- |
| 刚装入的程序怎样变成可调度的任务 | [kernel_api.rs](src/kernel_api.rs)、[elf_loader.rs](src/elf_loader.rs)、[argv_stack.rs](src/argv_stack.rs) 和 [task.rs](src/task.rs) |
| `brk` 按字节增长时，哪一步要分配新页 | [user_brk.rs](src/user_brk.rs) 中的 `UserHeap::change` |
| 时钟到期时，哪一个任务会继续执行 | [sleep.rs](src/sleep.rs)、[task.rs](src/task.rs) 和 [task_switch.S](src/task_switch.S) |
| `cat notes` 怎样查到文件 | [minifs_user.rs](src/minifs_user.rs) 中的 `dispatch` 和 [minifs.rs](src/minifs.rs) 中的 `MiniFs` |
| shell 用 `cat notes` 启动子任务时，参数个数为什么是 2 | [spawn.rs](src/spawn.rs) 的 `arguments` 和 [argv_stack.rs](src/argv_stack.rs) 的 `Frame::prepare` |
| 前台程序退出后，shell 怎样拿回输入权 | [task.rs](src/task.rs) 的 `exit` 先调用 [stdio.rs](src/stdio.rs) 的 `on_task_exit`，再调用 [mq.rs](src/mq.rs) 的 `complete_task` |
| 输入 `mgba pokemon.gba --frames 50` 后，颜色和按键怎样传递 | [display_submit.rs](src/display_submit.rs)、[input.rs](src/input.rs)、[graphics_api.rs](src/graphics_api.rs) 和 [dma.rs](src/dma.rs) |

完整工程与学生工程共用 `/tmp/oslab/kernel.elf`。更换工程、改动代码或重启虚拟机后都要重新构建。移动时可以把整个 `rust-kernel/` 带走，把课程资源留在 `~/oslab`。[最后一份差异](stages/to-complete.patch)展示了实验十二到完整内核之间的变化。公开行为以[功能规范](../../docs/spec.pdf)为准。

若想在入口处停下来，构建后执行 `make debug`，另开一个终端进入同一目录执行 `make gdb`。在 `oslab_main` 处试 `info registers pc sp gp` 和 `x/8i $pc`。结束时依次输入 `detach`、`quit`，回到第一个终端按 Ctrl+C。公开测试不需要调试器。
