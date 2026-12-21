# 哪些文件可以运行

前四项用入口为 `0x10000` 的程序。三个段从 `0x10000`、`0x11000`、`0x12000` 开始，权限依次是 RX、R、RW。逐字节检查段内容、BSS 和段末页的空余部分，还要检查 16 张栈页的权限和栈下方的保护页。程序无参数，输出末尾各有一个 LF，正常退出值为 0。运行后直接销毁借来的空间应返回 `-1`，随后 `join` 成功。

前两项还会各运行几个小程序。每个程序只做一次越权访问，`join` 应得到 `reason=2`。若访问成功，程序就会正常退出，状态值为 99。

其余 11 项使用改过的文件，每份只改一处。测试先在任务号的输出位置写入 123。创建应返回 `-8`，把 123 改成 0，保持输入和空闲页数不变。每项最后重试合法 C 程序，仍应输出、退出并回收。

整组调用 `oslab_judge_lab_5_group_loader_testcase()`。

## `elf.load-c · ELF-LOAD-01`　装入 C 程序

`elf.load-c.elf` 输出 `elf-c: write reached`。随后分别尝试写代码段、写只读数据段、执行可写数据段里的返回指令。

- `oslab_judge_lab_5_case_elf_load_c_testcase()`

## `elf.load-rust · ELF-LOAD-02`　装入 Rust 程序

`elf.load-rust.elf` 输出 `oslab rust user elf`。入口处先检查无参栈。退出值 14 表示 `sp` 越界或未对齐，15 表示 `a0` 非零，16 表示 `a1` 没指向 `sp+8`，17 表示开头三个 64 位数中有非零值。随后另用两个程序分别读栈下方的保护页、执行栈上的返回指令。

- `oslab_judge_lab_5_case_elf_load_rust_testcase()`

## `elf.sectionless · ELF-LOAD-03`　删掉节表信息

把 C 文件头中节表偏移、项数、项大小和字符串表索引都改成 0。程序头仍完整，应与原 C 程序输出相同。

- `oslab_judge_lab_5_case_elf_sectionless_testcase()`

## `elf.section-poisoned · ELF-LOAD-04`　节表偏移落在文件之外

只改坏节表位置，保留程序头和段字节。仍应执行原 C 程序，不能跟着偏移读越界。

- `oslab_judge_lab_5_case_elf_section_poisoned_testcase()`

## `elf.reject.truncated-header · ELF-LOAD-05`　文件头缺字节

文件还不足 64 字节就结束。读取头字段前应先拒绝。

- `oslab_judge_lab_5_case_elf_reject_truncated_header_testcase()`

## `elf.reject.truncated-phdr · ELF-LOAD-06`　程序头表缺项

头中声明的整张表延伸到文件末尾之外。即便第一项可读也要拒绝。

- `oslab_judge_lab_5_case_elf_reject_truncated_phdr_testcase()`

## `elf.reject.truncated-segment · ELF-LOAD-07`　段数据没写完

程序头完整，但一个 `PT_LOAD` 指定的文件区间超出实际文件，不能把缺失部分当成 BSS。

- `oslab_judge_lab_5_case_elf_reject_truncated_segment_testcase()`

## `elf.reject.range-overflow · ELF-LOAD-08`　段尾绕回低地址

`p_memsz` 使虚拟起点加内存长度溢出。应在对齐或建立映射前发现。

- `oslab_judge_lab_5_case_elf_reject_range_overflow_testcase()`

## `elf.reject.overlapping-loads · ELF-LOAD-09`　装载段与其他段或设备页重叠

先让两个 `PT_LOAD` 共用一页。再分别把 4105 字节的数据段移到 `0x101000` 和 `0x0ffff000`，前者从实时时钟页开始，后者有 9 字节落在串口页。三份都应拒绝。

- `oslab_judge_lab_5_case_elf_reject_overlapping_loads_testcase()`

## `elf.reject.entry-nonexec · ELF-LOAD-10`　四个不合法的入口

四份文件各改一个字段。第一份的入口在只读数据段。第二份的入口是奇地址 `0x10001`。第三份保留入口 `0x10000`，把 RX 段的 `p_filesz` 改成 0。第四份的入口 `0x10800` 落在同一张 RX 页里，却已经过了段尾。四次创建都应返回 `-8`。

- `oslab_judge_lab_5_case_elf_reject_entry_nonexec_testcase()`

## `elf.reject.wrong-machine · ELF-LOAD-11`　机器类型不符

文件头把目标机器写成了 x86-64，本机只能执行 RISC-V 程序。

- `oslab_judge_lab_5_case_elf_reject_wrong_machine_testcase()`

## `elf.reject.unsupported-interp · ELF-LOAD-12`　程序要求解释器

程序头出现 `PT_INTERP`，本课程没有装载解释器的步骤。

- `oslab_judge_lab_5_case_elf_reject_unsupported_interp_testcase()`

## `elf.reject.unsupported-dynamic · ELF-LOAD-13`　程序需要动态链接

程序头出现 `PT_DYNAMIC`，应拒绝这个文件。

- `oslab_judge_lab_5_case_elf_reject_unsupported_dynamic_testcase()`

## `elf.reject.unsupported-tls · ELF-LOAD-14`　程序带有线程局部存储段

发现 `PT_TLS` 时拒绝，不能直接略过它运行。

- `oslab_judge_lab_5_case_elf_reject_unsupported_tls_testcase()`

## `elf.reject.unsupported-unknown · ELF-LOAD-15`　程序头类型未知

出现允许集合之外的类型，不能按 `PT_NULL` 忽略。

- `oslab_judge_lab_5_case_elf_reject_unsupported_unknown_testcase()`
