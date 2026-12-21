# Rust 用户程序

[rm](apps/rm/README.md) 和 [editor](apps/editor/README.md) 都是 `no_std` 程序。第一次读用户态 Rust，可以先看 [rm 的入口](apps/rm/src/main.rs)。程序只有一个文件名参数，入口里却会看到 `argc=2`。`argv[0]` 是 `rm`，`argv[1]` 才是要删的名字。

两个程序都用 [oslab_app::rust_app_entry!](lib/app/src/lib.rs) 定义 `_start`。内核用 `a0`、`a1` 传入 `argc` 和 `argv`，宏调用程序函数，再把它的返回值交给 `exit`。[linker.ld](linker.ld) 让代码从 `0x10000` 开始，可执行段、只读段和读写段分开占页。清零 `.bss`、分配用户栈和写入参数是装载器的工作。

这两个应用都能在没有用户堆的情况下运行。编辑器在 `.bss` 里留了 102400 字节，正好装得下一个普通槽的内容。文件和队列的调用方式见 [Rust 用户库](lib/README.md)。

## 维护和扩展

课程镜像里已有这两个应用。要改程序，在本目录运行

```sh
make all
riscv64-unknown-elf-readelf -h -l build/editor.elf
```

编译需要 GNU make、Python 3、rustup、`nightly-2026-09-01` 工具链及其 `rust-lld` 和 `riscv64imac-unknown-none-elf` 目标。`TOOLCHAIN` 与 `TARGET` 可以覆盖默认值。课程用小端 RV64 和 64 位指针。`Cargo.lock` 和本地依赖都在 `user/rust` 内，整个工程可以单独移动。构建使用 `--locked --offline`。

| 执行位置和命令 | 文件 |
| --- | --- |
| 本目录 `make all` 或 `make build` | `build/rm.elf`、`build/editor.elf` |
| 本目录 `make editor BUILD_DIR=build-custom` | `build-custom/editor.elf` |
| `apps/rm` 或 `apps/editor` 下 `make all` | 当前目录的 `build/rm.elf` 或 `build/editor.elf` |

Cargo 中间文件在 `BUILD_DIR` 的 `target/` 下。`make clean` 清理指定的构建目录。也可以直接运行 [tools/build.py](tools/build.py)，用 `--app`、`--build-dir`、`--toolchain`、`--target` 指定同样的选项。

放入 MiniFS 以前，生产工具会去掉非加载的调试信息和临时链接标签，保留函数和对象的静态符号。查看 ELF 的实际字节数时要与文件槽容量比较。`.bss` 占用的内存不必全写进文件。
