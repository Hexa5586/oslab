# 页数不够和物理页重用

测量空闲页数，完成一轮创建、运行、回收后重新测量。下列用例通过公开的分配和映射接口安排可用页，不要求装载器按某种顺序选页。

整组调用 `oslab_judge_lab_5_group_recovery_testcase()`。

## `elf.oom-rollback · ELF-RECOVERY-01`　15 页连用户栈都放不下

C、Rust 程序各试三次。`main` 留 1 页，`zero-free` 留 0 页，`fifteen-free` 留 15 页。单是用户栈就要 16 页。每次装载都应返回 `-12`，任务号从 123 清成 0，原文件不变。随即重新申请，应分别取到 1、0、15 页，再申请就要报内存不足。归还所有页后用原文件重试，输出、退出和回收都应正常。

- 全部　`oslab_judge_lab_5_case_elf_oom_rollback_testcase()`
- C　`oslab_judge_lab_5_case_elf_oom_rollback_C_testcase()`
- Rust　`oslab_judge_lab_5_case_elf_oom_rollback_Rust_testcase()`

## `elf.load-repeat · ELF-RECOVERY-02`　同一个程序连跑三次

同一次启动里三次装入同一个 C 程序，应当拿到三个互不相同的正任务号。每次都输出 `elf-c: write reached` 加 LF，退出值为 0，回收后容量恢复。

- `oslab_judge_lab_5_case_elf_load_repeat_testcase()`

## `elf.physical-reuse · ELF-RECOVERY-03`　原来的代码页回到页池了吗

C 和 Rust 分别记录程序 A 的入口所用物理页。A 以 33 退出并回收后，用 `page_alloc` 申请，必须能重新拿到这张页。归还所取的页，可用页数回到初值。

- 全部　`oslab_judge_lab_5_case_elf_physical_reuse_testcase()`
- C　`oslab_judge_lab_5_case_elf_physical_reuse_C_testcase()`
- Rust　`oslab_judge_lab_5_case_elf_physical_reuse_Rust_testcase()`

## `elf.new-code-visible · ELF-RECOVERY-04`　同一张页里换了指令

程序 A 和 B 的入口、段布局和非执行段内容相同，代码不同。C 和 Rust 各让 A 以 33 退出，回收后取得它的入口物理页。装入 B，用撤销、重新映射和复制把 B 的指令放在这张页，恢复 RX 权限。两次入口物理地址必须相同，B 应以 66 退出。最后检查回收后的页数。

- 全部　`oslab_judge_lab_5_case_elf_new_code_visible_testcase()`
- C　`oslab_judge_lab_5_case_elf_new_code_visible_C_testcase()`
- Rust　`oslab_judge_lab_5_case_elf_new_code_visible_Rust_testcase()`
