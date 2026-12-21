# 收发的字节能逐个对上吗

前三项只用 `put` 和 `flush`。从开始发送到排空，驱动里多印的调试信息也会被计入输出。后三项只用 `try_get`，测试工具会在收到就绪提示后自动送入字符。

整组调用 `oslab_judge_lab_1_group_uart_testcase()`。

## `uart.tx.single · UART-01`　只发一个 A

调用 `put(65)`，随后排空。只应收到一个字节 `0x41`。

- `oslab_judge_lab_1_case_uart_tx_single_testcase()`

## `uart.tx.ordered · UART-02`　换行有没有多出一个字节

依次发送 `UART ordered text: abc XYZ 0123456789`，再发一个 LF 并排空。结果与发送顺序逐字节相同，末尾没有额外的 CR。

- `oslab_judge_lab_1_case_uart_tx_ordered_testcase()`

## `uart.tx.long · UART-03`　最后一行也要发完

连续发送 128 行 `UART flush line: abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789`，每行以 LF 结尾。每行 82 字节，共 10496 字节。所有内容应按顺序到达，`flush` 能返回。后续输出也可能让硬件继续发送，所以还要自己核对等待条件。

- `oslab_judge_lab_1_case_uart_tx_long_testcase()`

## `uart.rx.empty · UART-04`　没有人按键时也能返回

不注入输入，连续读 8 次。每次都应立即得到 `-1`。

- `oslab_judge_lab_1_case_uart_rx_empty_testcase()`

## `uart.rx.once · UART-05`　一个 R 只能读一次

送入 `R`，第一次读到的字节应为 `82`。再读一次，应当得到 `-1`。

- `oslab_judge_lab_1_case_uart_rx_once_testcase()`

## `uart.rx.ordered · UART-06`　逐个接收四个字母

每次就绪后送一个字母，依次是 `U`、`A`、`R`、`T`。按原顺序恰好读到这四个字节，每次取走后紧接着的空读都返回 `-1`。

- `oslab_judge_lab_1_case_uart_rx_ordered_testcase()`
