# 实验一　让串口发出一个 A

刚写好 `oslab_uart_put` 和 `oslab_uart_flush` 时，可以先单独试发送。在 `oslab_main` 中调用下面的函数。保留末尾的关机代码，让宿主收到完整的结果。

```c
oslab_judge_lab_1_case_uart_tx_single_testcase();
```

Rust 里的同一个调用写成

```rust
unsafe { lab_api::oslab_judge_lab_1_case_uart_tx_single_testcase() };
```

保存后在自己的工程里执行 `make build`，再执行 `make judge`。选中 `uart.tx.single`，只看这一项。它应该收到一个字节 `0x41`。若收到两个字节，先看驱动有没有额外输出换行或调试信息。发送期间输出的每个字节都会算进去。

## 什么时候跑完整的六项

写好 `oslab_uart_try_get` 后，把单项调用换成 `oslab_judge_lab_1_testcase()`。这里就一个组，用 `oslab_judge_lab_1_group_uart_testcase()` 也可以。

前三项依次发送一个 A、一行字符、10,496 个字节。后三项检查空读、取一次和按序取多个字节。测试会自己送入字符，等待时不用敲键盘。读完一个字节后再读一次，应当得到 `-1`。两次都读到同一个字符，值得检查返回前有没有真的读过 RBR。

想看终端如何显示每个字节，见[运行记录](../README.md#运行记录)。六项的输入和逐项入口见[任务书的实验一](../../docs/lab-requirements.pdf)。
