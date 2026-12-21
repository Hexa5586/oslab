# 宿主怎样读判题结果

在 Ubuntu 终端里执行 `make judge`，启动器会把串口输出写进 `uart.log`，同时把同一份字节交给这里的 Python 代码。程序跑哪些用例、什么时候返回 shell 都由内核决定。菜单和命令行参数只筛选报告范围。

## 从字节到结果

1. [stream_judge.py](stream_judge.py) 读取 [catalog.toml](../../../catalog.toml)。在普通输出中，只有行首带指定前缀的记录按 UTF-8 JSON 解析。每次调用从 `begin` 开始，按 `attempt` 关联后续检查。检查编号、数据类型和要求的阶段必须相符。
2. 精确输出区间按字节比较。[uart_observations.py](uart_observations.py) 根据实际输入的时间点和输出位置检查应用行为。[pixel_evidence.py](pixel_evidence.py) 读取 QMP 截图，逐像素核对。
3. [judge_results.py](judge_results.py) 把每次判定追加到 `records.jsonl`。若收到的字节有差异，`detail` 指出从零开始的偏移及首个不同值。完整的十六进制内容仍在精确输出检查的 `expected` 和 `actual` 里。
4. [judge_terminal.py](judge_terminal.py) 在交互终端显示普通日志和用例进度，自动测试的长输出只显示长度。`make judge V=1` 和非交互运行会直接显示原始字节。

## 怎样看汇总

`summary.json` 的 `actual_cases` 记录执行过的用例，`counted_cases` 记录本次要判定的用例。选中了却没跑的项目只在后者出现。重复调用同一用例时，每次的结果都保留，较早的失败不会被后一次通过覆盖。

`completion.base` 与 `completion.optional` 分别汇总基础和选做部分。

| 字段 | 含义 |
| --- | --- |
| `selected`、`counts` | 选中数、按结果分类的各项数量 |
| `complete` | 所选部分的每个阶段和变体都有最终判定。功能不符的 `FAIL` 可以是完整判定，`INVALID`、`CRASH`、`TIMEOUT` 不算完整。 |
| `passed` | 选中至少一项，且各项都通过 |
| `status` | `PASS`、`NOT_RUN`、`INCOMPLETE`、`FAIL` 或 `NOT_SELECTED` |

只选实验九的选做组或实验十二时，`basis` 为 `optional`。选了任何基础项则为 `base`。
`completion.passed` 取对应部分的结果。最外层的 `passed` 还要求进程、输入处理和评判过程正常。
查分请看 `results` 中每个用例的 `earned_points`。最外层的 `earned_points` 是它们的和，独立于 `passed` 和进程退出码。每个用例的必要阶段与变体都通过，该项就取得全部分值。同组其他项失败、缺记录或超时，都不清除这项的得分。

例如实验一只在 `uart.tx.long` 失败。前两项各得 `2/3`，后三项各得 1，汇总为 `13/3` 分，满分 5。此时 `make judge` 以非零状态退出，运行记录仍在。

回车选中组时，范围是组内所有用例的全部阶段。只有一个用例的组直接列出该用例。只看某个阶段时，`selected_phases` 写出阶段名，`selected_seen` 和 `selected_required` 只数这一部分。比如 `vm.bad-pointer` 只选 `main`，可以是 `1/1`、`PASS`，同时 `coverage_missing` 仍有 `C/abi` 和 `Rust/abi`，`earned_points` 仍为 0。

基础项都有记录时可先写 `scope-summary.json`。此时 `scope_complete` 可能为假，选做也齐全后会再次更新。阶段汇总不能证明进程已正常结束。提交时使用运行结束后的 `summary.json`。

## 等待时间

`StreamJudge.timeout_reason()` 用单调时钟计时。正在运行的所选用例从 `begin` 算起，按登记的组时限等待。打印日志和新增检查不会重新计时。等第一条记录或上一条结束后等下一条，默认上限为 180 秒。所选基础项都有记录之后，普通 shell 可以持续交互。只选实验九的选做组或实验十二时，同样等所选项都有记录。

超时原因写入 `process.timeout_detail`，`stop_reason` 为 `timeout`。负责启动 QEMU 的脚本处理停止和清理，判定程序只读结果。
