# 公开测试的串口记录格式（第 2 版）

本说明供维护测试的人查阅。[protocol.h](protocol.h) 列出用于记录结果的 C 函数。[catalog.toml](../../catalog.toml) 规定哪些检查、阶段和语言变体必须有结果。学生完成初始化，调用实验、组、用例或阶段入口，等它清理后返回。

## 从哪儿取结果

- 想看一条命令如何执行，先读所在实验目录的 `README.md` 和 `cases.md`。对应的学生版说明在[任务书](../../../docs/lab-requirements.pdf)。
- 观察串口时，测试程序会先划定输出范围。正文里的 `PASS` 只是一段普通文字。下面的 `begin`、`check` 和 `end` 才组成一条结果记录。
- 检查用户态计算结果时，测试程序也可以在回收任务之前从用户数据页读回，例如[消息记录](../mq-test/README.md)和[图形调用](../../lab12-graphics/graphics-workloads/direct.c)。检查画面还要等宿主取到像素。
- 遇到错误时，只报告走过的步骤。已经有一次成功，仍不能代替缺失的另一个阶段或语言变体。查实际执行到哪里，先看 `uart.log`，再看 `records.jsonl` 和 `summary.json`。

## 边界

普通串口输出可以包含任意字节。课程库在行首写 `@@OSLAB-JUDGE `，再写一个 UTF-8 JSON 对象和 LF。对象的 `schema_version` 为整数 2。开始一次调用之前，库先发一个 LF，以免上一个程序的最后一行没有换行。输出窗口的结束标记前绝不能加这个 LF。

一次开机内只有一个正在进行的测试用例，用户任务仍然可以并发执行。课程代码在不会干扰任务输出时发出完整记录。用户程序实际打印的内容经过学生实现的 `write`。计时、纯计算及串口精确测量期间暂停辅助日志。

## 一次调用

| event | 使用哪些字段 |
| --- | --- |
| `begin` | `attempt` 从正整数开始，按调用递增。`lab`、`group`、`case_id`、`name`、`variant`、`phase` 标明用例。组名只取末段，默认变体为 `default`，默认阶段为 `main`。 |
| `check` | `attempt`、`check_id`、`label`、`expected`、`actual`。两个值必须属于同一种类型，只能是整数、布尔值或字符串。64 位整数不能转浮点后比较。 |
| `end` | `attempt`、`status`、`checks`、`detail`。内核可报告 `PASS`、`FAIL`、`UNIMPLEMENTED`、`PREREQUISITE` 或 `INVALID`。`checks` 包括宿主产生的字节检查和图形检查。 |

登记在 [catalog.toml](../../catalog.toml) 的固定预期在宿主核对。可用页数等动态基线要从同一运行中测量。只有必要检查齐全、所有比较通过、要求的清理完成后才能通过。检查编号不能重复。记录身份不符、缺失必要检查、孤立结束、JSON 键重复、非法 UTF-8 或机器记录只有半行时，保留错误。进程中断或超时，按当时已有记录分别判定。之后重复执行同一用例，不能覆盖此前失败。

## 外部输入和观测

- `input` 的 `device` 为 `uart` 时，`hex` 表示发送的字节。带 `after_hex` 时，等真实输出出现指定字节串后再发。多个请求按顺序匹配。`keyboard` 请求提供 `code`、`down`、`pairs`，运行层发送按键后回送 K。
- `output_begin` 提供从 1 递增的 `index` 及 `expected_hex`。紧凑编码的 `output_end` 含相同的 `attempt` 和 `index`。宿主把中间所有字节与预期比较，生成 `output.bytes.N`。内容可以是二进制或无末尾换行的文本。窗口内保留结束标记，不把其他内容当作新的控制请求。此前登记的输入仍按约定送达。
- `observe_begin` 给出 `index`、`oracle` 和 `variant`，结束标记同上。宿主用实际输入的位置、屏幕内容和文字顺序检查应用，生成 `observe.uart.N`。
- `graphics_capture` 给出 `index`、`pattern`、`width` 和 `height`。运行层保存 QMP 截图后回送 C。宿主读取整幅图，生成 `graphics.pixels.N`。确认字符不含判定结果。

当前串口发送用例都在 `output_end` 后继续返回。窗口内只运行学生的发送和排空函数。字节正确只能说明内容相符、函数已返回。后续辅助发送可能推动硬件继续排空，无法据此单独判断 `flush` 返回时的 TEMT。

## 保存与显示

启动器把每一块原始字节立即写进 `uart.log`，输入处理使用相同字节。交互式 `make judge` 的显示跟随同一个解析器，普通串口按收到的顺序显示，提示符不等换行。长输出和应用画面显示实收长度，原始记录不作修改。`make run`、`make judge V=1` 和非交互运行直接显示串口字节。

[宿主工具](host/) 说明结果文件、时限和异常退出。回归时用同一份 ELF 核对输入和进程结果。菜单筛选不应改变实际执行的用例。各项检查可在[宿主测试](tests/)中单独运行。
