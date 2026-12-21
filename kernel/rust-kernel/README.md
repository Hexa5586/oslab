# Rust 内核工程

打开 [src/main.rs](src/main.rs)，找到 `oslab_main`。先别改代码。在这个 README 所在的目录打开终端，依次运行

```sh
make build && make run
```

看到 `[框架启动 10]` 后，终端会停下来。看看入口的最后一行。处理器在 `runtime::oslab_unimplemented()` 里等着。回到启动它的终端按 Ctrl+C。
如果看见 `原因=interrupted`，随后 `make` 报 `Error 130`，说明这次是手动停止的。再找到终端上“原始输出”指向的文件，就做完了指导书里实验零的启动练习。

## 实验一第一次判题

指导书的串口一章从打印 `Hello,World!` 开始。先写好 `oslab_uart_put`、`oslab_uart_try_get` 和 `oslab_uart_flush`，再把下列代码放到 `oslab_main` 开头，保留原来的等待语句。

```rust
unsafe { lab_api::oslab_judge_lab_1_testcase() };
let _ = console::write_line(format_args!("UART done"));
console::flush();
let _ = sbi::oslab_sbi_system_reset(0, 0);
```

保存源码，重新构建，等这次构建成功再启动评判。

```sh
make build && make judge
```

按 → 展开 `all`，按 ↓ 移到实验一，回车。六个用例会依次检查发送和接收，所需字母由测试提供。
测试函数返回后，我们再让固件关机。这次等它自行结束，看看有没有 `PASS 6` 和 `记录 6/6`。
菜单决定报告哪些结果，入口里的函数调用决定运行哪些用例。选了却没调用时，会看到 `NOT_RUN`。

想只看一项，在实验一上按 → 展开。想取消，用 Esc。新实验要先准备好对应功能，用法见[实验任务书](../../docs/lab-requirements.pdf)。
[公开用例说明](../../labs/README.md)介绍怎样看长输出、阶段缺失和选做结果。

## 改过代码，为什么输出没变

`make run`、`make judge` 和 `make debug` 直接运行 `/tmp/oslab/kernel.elf`。
三个命令默认只用终端。实验十二手动试图形和键盘，用 `make run display=1`。评测或调试时也可以加 `display=1`。直接运行工具脚本时写 `--display=1`。
这个文件由最近一次成功的构建更新，C、Rust 和两套完整参考工程共用它。
改代码、切换工程或重启虚拟机后，先在当前目录执行 `make build`。

本次构建失败、本地 `build/kernel.elf` 缺失或与共用文件不同时，`make run`、`make judge` 和 `make debug` 都会停在启动之前。修正错误，在当前目录重新执行 `make build`。旧的运行记录仍在。
两份文件相同也只能说明上次构建成功，不能说明刚保存的修改已经编译。需要看完整命令时，在末尾加 `V=1`。

| 我想看什么 | 从哪里找 |
| --- | --- |
| 函数地址和对应指令 | `build/kernel.map` 和 `build/kernel.dis` |
| 启动时映射的虚拟地址、物理地址和权限 | `build/page_table_map.S`，先找串口对应的 `uart-mmio`。 |
| 这次运行的文件、SHA-256、QEMU 参数和退出原因 | `build/launch-*/launch.json` |
| 完整的串口字节 | 同一目录的 `uart.log`。终端里要逐条显示，用 `make judge V=1`。 |
| 每次调用和最终判定 | 同一目录的 `records.jsonl` 和 `summary.json` |

每次启动都会建立新目录。`make clean` 清理本地编译产物，保留 `build/launch-*` 和共用 ELF。
准备提交时把引用的运行目录另外保存好。要把这个工程移出去写，可以复制整个 `rust-kernel`，保留 `~/oslab` 中的教材、固件和测试输入。

## 在哪里接着写

进入 `oslab_main` 时，处理器在 S 态，已启用 Sv39，正式栈和 16 MiB 内核堆已经可用，S 态中断仍关闭。
启动顺序见 [boot/start.S](boot/start.S)，各段的地址见 [kernel.ld](kernel.ld)。
工程用 `#![no_std]` 构建静态库，入口写在 `src/main.rs`。增加 `src/uart.rs` 后，在入口文件里写 `mod uart;`，编译器才会把这个模块编进来。
向其他对象提供约定的 C 接口时，要同时核对 `#[unsafe(no_mangle)]`、`extern "C"`、参数与返回类型。
工具链和依赖已经装在课程虚拟机里，`make build` 按 `Cargo.lock` 离线构建。

| 要找的内容 | 文件 |
| --- | --- |
| 入口、模块声明和 panic 处理 | [src/main.rs](src/main.rs) |
| 机器地址、内存范围、计时频率 | [config/platform.rs](config/platform.rs) |
| 实验入口、课程输入和跨语言函数声明 | [lib/lab_api.rs](lib/lab_api.rs) |
| 调用号、错误码、用户与内核共用的数据布局 | [lib/abi](lib/abi/) |
| 格式化输出和读行 | [lib/console](lib/console/) |
| 固件调用、内核堆和运行支持 | [lib/sbi](lib/sbi/)、[lib/heap](lib/heap/)、[lib/runtime](lib/runtime/) |
| 显卡、键盘和 DMA 适配 | [lib/virtio](lib/virtio/) |

`console` 还要调用我们写的串口驱动。`lib/heap` 已经把 Rust 的全局分配器接到本工程的堆上，普通物理页的管理从实验四开始自己实现。
与 C 共用的结构使用 `#[repr(C)]` 和固定宽度字段，可以直接使用 `crate::abi` 里的定义。

### 要把页分配表放在哪里

实验四要在不同函数中访问同一份数组。可以把数组放在 [`runtime::KernelCell`](lib/runtime/src/state.rs) 里。在函数外声明它，在函数内短暂借用。

```rust
static USED: crate::runtime::KernelCell<[bool; 4]> =
    crate::runtime::KernelCell::new([false; 4]);

fn free_count() -> usize {
    USED.with(|pages| pages.iter().filter(|&&taken| !taken).count())
}
```

这四格只用来试读写。闭包返回的是空闲格的数量，数组还在原处。等到调度器可以换任务，先退出 `with` 再切换，避免另一个任务也要用这份表。中断处理程序能访问同一份数据时，还要安排好中断开关。`with` 不替我们关中断，`try_with` 在已经被借用时直接返回 `None`。

### 课程输入的地址

| 内容 | 物理起点 | 内核虚拟起点 | 预留空间与已用区的权限 |
| --- | --- | --- | --- |
| MiniFS 镜像 | `0x83023000` | `0xffffffc003023000` | 36 MiB，读写 |
| 公开测试代码和常量 | `0x85423000` | `0xffffffc005423000` | 4 MiB，读、执行 |
| 课程输入目录 | `0x85823000` | `0xffffffc005823000` | 8 MiB，只读 |

链接脚本里的 `start` 和 `end` 限定预留空间，`used_end` 指向已用区末尾之后的第一个字节。挂载镜像时用 `__ramdisk_used_end - __ramdisk_start` 求长度。分配物理页时要排除整个预留区。

输入目录里有多个文件，包含刻意损坏的测试数据。用 `oslab_course_input_count`、`oslab_course_input_name` 和 `oslab_course_input_size` 查名称与长度。
`oslab_course_input_copy` 把一个文件复制到可写缓冲区，成功返回字节数，名称不存在或容量不足返回 -1。拿到字节后，还要由自己写的程序校验、解析和装载。

## 想在入口处停下来看

先构建。在第一个终端里执行 `make debug`，留着这个窗口。另开一个终端，进入同一工程，执行 `make gdb`。
在 `oslab_main` 停下后，用 `info registers pc sp gp` 看寄存器，用 `x/8i $pc` 看接下来的指令。
结束时依次输入 `detach` 和 `quit`，再回到第一个终端按 Ctrl+C。公开测试不需要 GDB。
