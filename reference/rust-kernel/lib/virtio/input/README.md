# Rust 键盘驱动

在实验十二搜到 `DeviceID=18` 的窗口后，先构造 `MmioTransport`，交给 `VirtIOInput::<KernelHal, _>::new`。`KernelHal` 的接法见 [设备库说明](../README.md)。

用 `InputAdapter::attach(device, KEYBOARD_SOURCE)` 识别键盘。键盘和指针设备（tablet）的编号都是 18，只有键盘支持 `KEY_A`。如果得到 `UnsupportedKeyboard`，继续查下一个窗口。实验十二只取键盘的事件。QEMU 可以给出空的同步事件能力位图，仍会送来 `SYN_REPORT`。

1. 调用 `ack_interrupt` 和 `poll`。每次最多收取 32 条已到达的原始事件。
2. 调用 `peek(&mut records[..capacity])` 查看能装下的完整更新。返回 0 就直接结束，不访问用户输出地址。
3. 检查用户声明的整段容量可写，用 `EventRecord::encode_le` 把每条记录写成 16 个小端字节。只复制实际取得的记录，成功后才 `commit(n)`。这段时间要独占队列。
4. 复制失败时不要调用 `commit`。下一次读取还能拿到这些按键。`read` 会在返回之前移除记录，适合确定不会失败的内核读取。

运行 `make build` 会编译本库。单独验证队列逻辑可以在本目录执行

```sh
cargo test --locked --offline --target "$(rustc -vV | sed -n 's/^host: //p')"
```

这条命令使用当前机器的目标架构。设备实际工作情况还要在 QEMU 里看。
