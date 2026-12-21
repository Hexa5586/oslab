# 实验四　先分一张页，再给用户程序一张私有页表

分配器刚写好时，先别创建任何地址空间。此时 40,925 张普通页都空着，正好可以把它们数一遍。后来要给用户程序用的根表、下级表和数据页都从这里取。

| 教材 | 做到哪一步 | 在内核里调用什么 |
| --- | --- | --- |
| 实验四 | 页池已初始化，尚未分出普通页 | [物理页组](physical-pages/README.md) `oslab_judge_lab_4_group_physical_pages_testcase()` |
| 实验四 | 写好了跨页复制 | 在物理页组后加 `oslab_judge_lab_4_case_vm_bad_pointer_testcase()` |
| 实验三、四联调 | 在私有页表下完成[用户态往返](../lab3-traps/README.md) | 物理页组之后先验实验三，再把跨页复制的单项调用换成 [Sv39 组](sv39/README.md) `oslab_judge_lab_4_group_sv39_testcase()` |
| 实验七后补验 | 用户程序能等待输入、读到字符并退出 | 用 `oslab_judge_lab_4_testcase()` 替换物理页和 Sv39 两个组的调用 |

每次改完代码先 `make build`，再 `make judge`。只测分配器时，展开实验四，选“物理页 4 项”。只看跨页复制时，依次展开实验四、`Sv39`、`SV39-06`，选 `main`。

## 为什么第一次看到 14/16

只调用物理页和 Sv39 两个组，选整个实验判定，全部做对时也只有 9 个用例通过。`vm.bad-pointer` 的内核检查已经完成，还缺 C、Rust 用户程序各一条记录，所以这一项显示 `NOT_RUN`。

在 [实验七做完输入等待](../lab7-scheduler/README.md)，再用实验四总入口补上两条记录。仍从所有普通页都空闲的状态开始。最终共 10 个用例、16 条记录。具体的页表操作和失败时应保留的内容见[任务书](../../docs/lab-requirements.pdf)的实验四。
