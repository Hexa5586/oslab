# 分配到最后一页

单核关闭中断，页池完成初始化，尚未分出普通页。每个入口先后使用 C 和 Rust 两种调用程序。两轮都要归还拿到的页，再核对总数。

整组调用 `oslab_judge_lab_4_group_physical_pages_testcase()`。

## `phys.unique · PHYS01`　同一页不能同时交给两个人

逐页申请，成功时先记下地址，暂不归还。应得到 40925 个不同的物理页首地址，每个都在普通页池内，且是 4096 的倍数。

- C、Rust　`oslab_judge_lab_4_case_phys_unique_testcase()`

## `phys.exhaustion · PHYS02`　最后一次失败有确切原因

拿到全部 40925 页后，在接收物理地址的变量里写入 123，再申请一次。应返回 `-12`，变量里仍是 123。

- C、Rust　`oslab_judge_lab_4_case_phys_exhaustion_testcase()`

## `phys.reuse · PHYS03`　只剩一个选择

耗尽以后只还一页，随后申请两次。第一次必须得到刚才那页，第二次返回 `-12`。全部归还后可用页数恢复。平常先分哪一页由实现决定。

- C、Rust　`oslab_judge_lab_4_case_phys_reuse_testcase()`

## `phys.reservations · PHYS04`　哪几次归还要拒绝？

分出的页须在普通页池内。将一张页的地址加 1、取页池起点前一页、拿刚还过的页，各调一次 `oslab_page_free`。三次都应返回 `-22`。再分配时仍能拿到 40925 页。

- C、Rust　`oslab_judge_lab_4_case_phys_reservations_testcase()`
