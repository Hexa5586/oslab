# 基础用户程序与库许可说明

本说明适用于当前独立 C 用户工程的 shell、cat，Rust 用户工程的 rm、editor，以及它们所用的基础调用库和链接输入。shell 包含固定缓冲解析与前台 spawn/completion 运行流程；cat/editor 的固定缓冲容量来自正式 MiniFS 槽容量 102400 字节。源码许可不表示相应内核功能已经实现或运行通过。

## 原创课程组件

Copyright (c) 2026 zhitian111. 下列组件为 OSLab 原创，采用仓库 [MIT LICENSE](../../LICENSE)。以下表格按实际组件名称记录来源。

| 组件 | 实际修改与来源 |
| --- | --- |
| C syscall wrappers | 课程寄存器 ABI 的基础用户调用包装，位于 `user/c/lib/syscall` |
| C user library | brk、消息队列、文件、spawn、字符串支持；本地 argc/argv 启动与类型包装由 `user/c` 持有 |
| C cat | 固定容量 whole-file 读取程序 |
| C shell | 固定缓冲解析器、前台启动与完成队列流程 |
| Rust syscall wrappers | 课程寄存器 ABI 的基础用户调用包装，位于 `user/rust/lib/syscall` |
| Rust user library | brk、消息队列和应用包装，本地 crate 依赖由 `user/rust/lib` 持有 |
| Rust rm | 有界文件删除程序 |
| Rust editor | 固定容量 whole-file 编辑程序 |
| C/Rust user ELF link layouts | 各语言工程本地的静态 RV64 RX/R/RW 分页链接与启动输入 |

两语言完整 ABI 声明分别位于 `user/c/include/oslab_abi.h` 和 `user/rust/lib/abi/src/lib.rs`；它们由本项目提供，采用MIT许可，不是第三方crate。C 类型包装位于本语言工程的 `oslab/abi.h`。syscall/brk的局部常量声明随各语言源码提供，正常构建直接使用本地声明；源码保留相应MIT SPDX和来源说明。

Rust workspace 的实际依赖快照为 `user/rust/Cargo.lock`。其中还登记默认未启用的graphics包装包；这不表示四个基础应用启用了图形选做接口。基础应用使用课程本地调用库；图形依赖按其实际来源单独说明。

## 静态 Rust 程序的第三方代码

Rust `core` 来自固定 `nightly-2026-09-01` 工具链（rustc `0dfb098f3`）。其上游许可为 `MIT OR Apache-2.0`；本项目选择 MIT 并附上完整 [Rust Project Developers MIT 原文](../third-party/rust-core-LICENSE-MIT.txt)。该说明适用于 rm 与 editor 的 ELF；`core` 由工具链提供，没有复制到课程源码树。

C正常链接使用`-nostdlib -nostartfiles -nodefaultlibs`。Rust core可能被内联进用户ELF，rm和editor均保留其许可说明；若实际构建增加其他运行库，按真实来源补充对应许可。

这些基础用户组件不包含 BusyBox、Toybox、GNU coreutils、xv6、musl、newlib 或第三方 Cargo 应用源码。图形驱动与 mGBA 的独立第三方来源由其对应许可说明提供。
