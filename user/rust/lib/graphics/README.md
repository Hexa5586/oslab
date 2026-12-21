# 从 Rust 程序提交图像和读取按键

给本地依赖 `oslab-graphics-v1` 启用 `graphics-v1` 特性，才能使用 [display_submit 和 input_read](src/lib.rs)。单独编译这个库时，在本目录运行

```sh
cargo +nightly-2026-09-01 build --locked --offline --release \
  --target riscv64imac-unknown-none-elf \
  --no-default-features --features graphics-v1
```

需要课程工具链和已安装的 RV64 目标。默认产物在 `user/rust/target/` 下，也可以用 `CARGO_TARGET_DIR` 指定目录。

| 调用 | 成功时 | 调用期间要留好什么 |
| --- | --- | --- |
| `display_submit` | `Ok(())`，内核已复制整帧 | 宽乘高再乘 4 字节，按 BGRA8888 排列 |
| `input_read` | `Ok(n)`，读出 n 条完整事件 | `capacity` 条 [GraphicsEvent](src/abi.rs) 的空间，每条 16 字节，按 4 字节对齐 |

这两个函数都使用裸指针。提交返回后才能改写原图。读按键时，`capacity` 用条数，范围是 1 至 16。没有事件或当前容量放不下第一组时，得到 `Ok(0)`。

内核在 `a0` 中给出 `-14` 时，库返回 `Err(14)`。提交返回正数、读取条数大于请求容量或超过 16，都会得到 `Err(22)`。
