/** @file
 * @brief 在内核里调用实验测试。
 *
 * 在 oslab_main 里准备好本章需要的功能，再选一个入口。以串口为例，
 * oslab_judge_lab_1_testcase() 跑整章，oslab_judge_lab_1_case_uart_tx_single_testcase() 只发一个 A。
 * 入口返回后可以继续运行自己的程序。make judge 菜单只决定给哪些用例判分。
 *
 * 同一用例有 C 和 Rust 两种调用时，直接用不带语言后缀的入口即可跑完两种。
 * 单语言入口供分步调试。一个内核就能完成两种调用，不用另写一套内核。
 */
#ifndef OSLAB_JUDGE_H
#define OSLAB_JUDGE_H

/** @name 实验一　串口收发
 * @{ */
/** @brief 先接好 put、try_get 和 flush。发送结束后，接收端也要能分清空闲和字节 0。 */
void oslab_judge_lab_1_testcase(void);

/** @brief 依次发一个字节、短文和长文，再试空轮询、单个字符和连续输入。 */
void oslab_judge_lab_1_group_uart_testcase(void);
/** @brief UART-01 · uart.tx.single　发送 65 并排空串口，只应收到一个字节 0x41。 */
void oslab_judge_lab_1_case_uart_tx_single_testcase(void);
/** @brief UART-02 · uart.tx.ordered　发送一行大小写字母和数字，末尾只有一个 LF。 */
void oslab_judge_lab_1_case_uart_tx_ordered_testcase(void);
/** @brief UART-03 · uart.tx.long　逐字节比较 10496 字节，检查最后一次 flush 能否返回。 */
void oslab_judge_lab_1_case_uart_tx_long_testcase(void);
/** @brief UART-04 · uart.rx.empty　没有按键时连续读八次，每次都应立即返回 -1。 */
void oslab_judge_lab_1_case_uart_rx_empty_testcase(void);
/** @brief UART-05 · uart.rx.once　送入 R，第一次读得 82，下一次读得 -1。 */
void oslab_judge_lab_1_case_uart_rx_once_testcase(void);
/** @brief UART-06 · uart.rx.ordered　依次送入四个字母，每次取走以后再读都应得到 -1。 */
void oslab_judge_lab_1_case_uart_rx_ordered_testcase(void);
/** @} */

/** @name 实验二　外部函数、固件、内核堆和平台
 * @{ */
/** @brief 从外部函数到平台边界，一共 11 项自测。完成回调练习后可换一组数自己验算。 */
void oslab_judge_lab_2_testcase(void);

/** @brief 练习外部调用、回调和资源访问。分配内核堆对象后，还会检查中断开关的状态。 */
void oslab_judge_lab_2_group_practice_testcase(void);
/** @brief interfaces.direct　调用另一个目标文件里的加法函数，7 加 5 得 12。 */
void oslab_judge_lab_2_case_interfaces_direct_testcase(void);
/** @brief interfaces.callback　外部函数把 8 交给回调，收到 24 后返回 26。回调只执行一次。 */
void oslab_judge_lab_2_case_interfaces_callback_testcase(void);
/** @brief interfaces.resource-boundaries　从链接符号读出各资源区的起点、已用长度和预留容量。 */
void oslab_judge_lab_2_case_interfaces_resource_boundaries_testcase(void);
/** @brief heap.allocate-read　在 16 MiB 堆上分配 97、193、4097 字节，核对对齐和写入的字节。 */
void oslab_judge_lab_2_case_heap_allocate_read_testcase(void);
/** @brief heap.invalid-preserve　拒绝不合法的请求，检查先前分配的三个对象是否完好。 */
void oslab_judge_lab_2_case_heap_invalid_preserve_testcase(void);
/** @brief heap.exhaust-preserve　逐块申请并写满 1 MiB，直到再也分不出来，再读回已有对象。 */
void oslab_judge_lab_2_case_heap_exhaust_preserve_testcase(void);
/** @brief heap.release-reuse　先归还一块 1 MiB 的内存再申请。最后归还所有对象，照原来的大小和数量再试一次。 */
void oslab_judge_lab_2_case_heap_release_reuse_testcase(void);
/** @brief heap.restore-sie　分别打开和关闭 SIE，查询、分配和释放后都应保留原值。 */
void oslab_judge_lab_2_case_heap_restore_sie_testcase(void);

/** @brief 对照平台常量和链接地址，判断一整页能否分配。这里还用不到页分配器。 */
void oslab_judge_lab_2_group_platform_testcase(void);
/** @brief platform.constants　对照 C、Rust 中的 13 个平台常量。 */
void oslab_judge_lab_2_case_platform_constants_testcase(void);
/** @brief platform.boundaries　按整页判断七个地址在保留区、普通页池还是 RAM 之外。 */
void oslab_judge_lab_2_case_platform_boundaries_testcase(void);
/** @brief platform.reservations　核对 11 段保留区的顺序和边界，算出剩余的普通页数。 */
void oslab_judge_lab_2_case_platform_reservations_testcase(void);
/** @} */

/** @name 实验三　陷阱、时钟与用户态
 * @{ */
/** @brief 先做实验三的时钟练习和实验四的私有页表，再运行这六个用户程序。 */
void oslab_judge_lab_3_testcase(void);

/** @brief 分别观察寄存器、返回地址、异常原因、未知系统调用、连续调用和时钟中断。 */
void oslab_judge_lab_3_group_trap_testcase(void);
/** @brief TRAP-01 · trap.registers　未知系统调用返回后，只有 a0 改为 -38，其余寄存器原样保留。 */
void oslab_judge_lab_3_case_trap_registers_testcase(void);
/** @brief TRAP-02 · trap.sepc　紧跟 ecall 的加法执行一次，t0 从 290 加到 291。 */
void oslab_judge_lab_3_case_trap_sepc_testcase(void);
/** @brief TRAP-03 · trap.scause　程序读地址 0 时终止，后面的指令没有改写第二个数。 */
void oslab_judge_lab_3_case_trap_scause_testcase(void);
/** @brief TRAP-04 · trap.bad-syscall　用户程序收到 -38 后加 45，以 7 退出。 */
void oslab_judge_lab_3_case_trap_bad_syscall_testcase(void);
/** @brief TRAP-05 · trap.continuous　连续三次 ecall，每次返回都留下标记，最后以 0x1234 退出。 */
void oslab_judge_lab_3_case_trap_continuous_testcase(void);
/** @brief TRAP-06 · trap.s-timer　时钟打断用户程序，返回后仍要算完两千万次循环。 */
void oslab_judge_lab_3_case_trap_s_timer_testcase(void);
/** @} */

/** @name 实验四　物理页、Sv39 和地址空间隔离
 * @{ */
/** @brief 先让 40925 张普通页全部空闲。整章还要用到实验七的输入等待，分步练习时请选下面的分组入口。 */
void oslab_judge_lab_4_testcase(void);

/** @brief 用 C 和 Rust 依次分完并归还普通页。请在第一次创建地址空间之前调用。 */
void oslab_judge_lab_4_group_physical_pages_testcase(void);
/** @brief PHYS01 · phys.unique　取走全部普通页，检查页首地址不重复、按 4096 字节对齐。 */
void oslab_judge_lab_4_case_phys_unique_testcase(void);
/** @brief PHYS02 · phys.exhaustion　最后一次申请应返回 -12。事先写入地址变量的 123 应保持不变。 */
void oslab_judge_lab_4_case_phys_exhaustion_testcase(void);
/** @brief PHYS03 · phys.reuse　拿完普通页再还一张，下一次申请只能取到这一张。 */
void oslab_judge_lab_4_case_phys_reuse_testcase(void);
/** @brief PHYS04 · phys.reservations　分出的页不能落入保留区。归还未对齐的地址、保留页或已经归还的页，应返回 -22。 */
void oslab_judge_lab_4_case_phys_reservations_testcase(void);

/** @brief 实验四的六项内核检查。先做完实验三的用户态往返，读写系统调用可以稍后补。 */
void oslab_judge_lab_4_group_sv39_testcase(void);
/** @brief 实验七后单独运行 vm.bad-pointer 的两种用户程序，核对 read、write 经过的地址和字节。 */
void oslab_judge_lab_4_group_sv39_abi_testcase(void);
/** @brief SV39-01 · vm.permissions　用户先把 65 改成 66。改映为只读以后仍能读到 66，写入和取指都应异常结束。 */
void oslab_judge_lab_4_case_vm_permissions_testcase(void);
/** @brief SV39-02 · vm.isolation　两个空间各自读到 65 和 66，不能读另一空间独有的页或内核专用页。 */
void oslab_judge_lab_4_case_vm_isolation_testcase(void);
/** @brief SV39-03 · vm.revoke　让用户读到 65，撤销映射后应读不到，重新映射后读到 66。 */
void oslab_judge_lab_4_case_vm_revoke_testcase(void);
/** @brief SV39-04 · vm.destroy　销毁 A 后页数恢复，新建的 B 查不到 A 原来的映射。 */
void oslab_judge_lab_4_case_vm_destroy_testcase(void);
/** @brief SV39-05 · vm.rollback　两次多页映射都应返回 -12。检查旧数据、新地址和剩余页数。 */
void oslab_judge_lab_4_case_vm_rollback_testcase(void);
/** @brief SV39-06 · vm.bad-pointer　内核部分。跨页读写 ABCD，检查缺页、只读、地址溢出时哪些字节必须保持不变。 */
void oslab_judge_lab_4_case_vm_bad_pointer_testcase(void);
/** @brief SV39-06 · vm.bad-pointer　输入 PQ。把 Q 读入只读页会失败。换成可写缓冲区，应该还能读到 Q。 */
void oslab_judge_lab_4_case_vm_bad_pointer_abi_testcase(void);
/** @} */

/** @name 实验五　装入和运行 ELF
 * @{ */
/** @brief 准备好用户地址空间、exit 和 write。测试会创建任务、运行用户程序并回收任务。 */
void oslab_judge_lab_5_testcase(void);

/** @brief 先运行正确的 C、Rust 程序，接着试各种不符合要求的 ELF。 */
void oslab_judge_lab_5_group_loader_testcase(void);
/** @brief ELF-LOAD-01 · elf.load-c　运行 C 程序，再试写代码、写只读数据和从数据页取指。 */
void oslab_judge_lab_5_case_elf_load_c_testcase(void);
/** @brief ELF-LOAD-02 · elf.load-rust　在 Rust 程序入口检查初始栈和参数，再试读保护页和从栈取指。 */
void oslab_judge_lab_5_case_elf_load_rust_testcase(void);
/** @brief ELF-LOAD-03 · elf.sectionless　删除节表信息后，仍能按程序头装入并运行同一个 C 程序。 */
void oslab_judge_lab_5_case_elf_sectionless_testcase(void);
/** @brief ELF-LOAD-04 · elf.section-poisoned　只改坏节表位置，装入和运行不应受影响。 */
void oslab_judge_lab_5_case_elf_section_poisoned_testcase(void);
/** @brief ELF-LOAD-05 · elf.reject.truncated-header　文件头没写完，应在读取头字段前拒绝。 */
void oslab_judge_lab_5_case_elf_reject_truncated_header_testcase(void);
/** @brief ELF-LOAD-06 · elf.reject.truncated-phdr　即使第一项能读，也要检查表中最后一项是否在文件里。 */
void oslab_judge_lab_5_case_elf_reject_truncated_phdr_testcase(void);
/** @brief ELF-LOAD-07 · elf.reject.truncated-segment　拒绝缺少文件字节的装载段，不能拿零填充代替。 */
void oslab_judge_lab_5_case_elf_reject_truncated_segment_testcase(void);
/** @brief ELF-LOAD-08 · elf.reject.range-overflow　计算虚拟地址加内存长度时发生溢出，应拒绝装入。 */
void oslab_judge_lab_5_case_elf_reject_range_overflow_testcase(void);
/** @brief ELF-LOAD-09 · elf.reject.overlapping-loads　段边界按页取整后重叠，应拒绝装入。 */
void oslab_judge_lab_5_case_elf_reject_overlapping_loads_testcase(void);
/** @brief ELF-LOAD-10 · elf.reject.entry-nonexec　入口地址可以读，但不能取指，应拒绝装入。 */
void oslab_judge_lab_5_case_elf_reject_entry_nonexec_testcase(void);
/** @brief ELF-LOAD-11 · elf.reject.wrong-machine　文件头指定 x86-64，应拒绝装入。 */
void oslab_judge_lab_5_case_elf_reject_wrong_machine_testcase(void);
/** @brief ELF-LOAD-12 · elf.reject.unsupported-interp　拒绝含 PT_INTERP 的文件。 */
void oslab_judge_lab_5_case_elf_reject_unsupported_interp_testcase(void);
/** @brief ELF-LOAD-13 · elf.reject.unsupported-dynamic　拒绝含 PT_DYNAMIC 的文件。 */
void oslab_judge_lab_5_case_elf_reject_unsupported_dynamic_testcase(void);
/** @brief ELF-LOAD-14 · elf.reject.unsupported-tls　拒绝含 PT_TLS 的文件。 */
void oslab_judge_lab_5_case_elf_reject_unsupported_tls_testcase(void);
/** @brief ELF-LOAD-15 · elf.reject.unsupported-unknown　遇到不在允许集合内的程序头类型，拒绝装入。 */
void oslab_judge_lab_5_case_elf_reject_unsupported_unknown_testcase(void);

/** @brief 在装入失败、连续运行和重用代码页之后核对资源与指令。 */
void oslab_judge_lab_5_group_recovery_testcase(void);
/** @brief ELF-RECOVERY-01 · elf.oom-rollback　装载失败后任务号清零、原文件不变、页数恢复。归还物理页，用同一文件重试。 */
void oslab_judge_lab_5_case_elf_oom_rollback_testcase(void);
/** @brief ELF-RECOVERY-01 · C　只剩一页或零页时装入 ELF。 */
void oslab_judge_lab_5_case_elf_oom_rollback_C_testcase(void);
/** @brief ELF-RECOVERY-01 · Rust　只剩一页或零页时装入 ELF。 */
void oslab_judge_lab_5_case_elf_oom_rollback_Rust_testcase(void);
/** @brief ELF-RECOVERY-02 · elf.load-repeat　把同一个 C 程序装入三次，核对三个任务号和回收后的页数。 */
void oslab_judge_lab_5_case_elf_load_repeat_testcase(void);
/** @brief ELF-RECOVERY-03 · elf.physical-reuse　A 退出后从页池再次取到它的入口物理页，归还后清点剩余页数。 */
void oslab_judge_lab_5_case_elf_physical_reuse_testcase(void);
/** @brief ELF-RECOVERY-03 · C　回收 A 的代码页。 */
void oslab_judge_lab_5_case_elf_physical_reuse_C_testcase(void);
/** @brief ELF-RECOVERY-03 · Rust　回收 A 的代码页。 */
void oslab_judge_lab_5_case_elf_physical_reuse_Rust_testcase(void);
/** @brief ELF-RECOVERY-04 · elf.new-code-visible　把 B 的代码放到 A 用过的物理页，A 以 33 退出，B 应以 66 退出。 */
void oslab_judge_lab_5_case_elf_new_code_visible_testcase(void);
/** @brief ELF-RECOVERY-04 · C　同一页上的新指令。 */
void oslab_judge_lab_5_case_elf_new_code_visible_C_testcase(void);
/** @brief ELF-RECOVERY-04 · Rust　同一页上的新指令。 */
void oslab_judge_lab_5_case_elf_new_code_visible_Rust_testcase(void);
/** @} */

/** @name 实验六　用户堆与 brk
 * @{ */
/** @brief 为每个空间单独记录用户堆的下界和当前末尾。运行前先接好 ELF 装入和 brk。 */
void oslab_judge_lab_6_testcase(void);

/** @brief 把用户堆放大再缩小，让另一个任务继续使用自己的堆。也要试试内存不足时的返回值。 */
void oslab_judge_lab_6_group_brk_testcase(void);
/** @brief BRK-01 · brk.byte-page　让堆尾跨过一页，缩回页内，再次增长时检查新页是否清零。 */
void oslab_judge_lab_6_case_brk_byte_page_testcase(void);
/** @brief BRK-02 · brk.bounds　映射冲突时堆尾不变。撤销冲突后能长到保护页起点，超过一个字节也要拒绝。 */
void oslab_judge_lab_6_case_brk_bounds_testcase(void);
/** @brief BRK-03 · brk.oom-rollback　暂停任务，只留一张空闲页。再次增长失败后核对堆尾、旧数据和剩余页数。 */
void oslab_judge_lab_6_case_brk_oom_rollback_testcase(void);
/** @brief BRK-04 · brk.user-buffer　缩堆前能输出 ABCD，缩堆后同一范围应返回 -14，一个字节也不输出。 */
void oslab_judge_lab_6_case_brk_user_buffer_testcase(void);
/** @brief BRK-05 · brk.exit-hygiene　回收写满 0xa5 的堆页，下一任务拿到这页时应读到全零。 */
void oslab_judge_lab_6_case_brk_exit_hygiene_testcase(void);
/** @} */

/** @name 实验七　轮转、抢占和等待
 * @{ */
/** @brief 先完成时钟抢占、睡眠和键盘等待。调度器要能在没有就绪任务时等到下一次唤醒。 */
void oslab_judge_lab_7_testcase(void);

/** @brief 用两种语言编写的任务检查抢占、让出、睡眠和输入等待。 */
void oslab_judge_lab_7_group_scheduler_testcase(void);
/** @brief SCHED-01 · sched.preempt　两个任务只计算，不主动让出。先运行的任务尚未结束，另一方也能开始计数。 */
void oslab_judge_lab_7_case_sched_preempt_testcase(void);
/** @brief SCHED-01 · C　两个计算任务都能被抢占。 */
void oslab_judge_lab_7_case_sched_preempt_C_testcase(void);
/** @brief SCHED-01 · Rust　两个计算任务都能被抢占。 */
void oslab_judge_lab_7_case_sched_preempt_Rust_testcase(void);
/** @brief SCHED-02 · sched.rr　记下两个任务的计数，核对两边的值都能再往前走。 */
void oslab_judge_lab_7_case_sched_rr_testcase(void);
/** @brief SCHED-02 · C　两个计数都能继续增长。 */
void oslab_judge_lab_7_case_sched_rr_C_testcase(void);
/** @brief SCHED-02 · Rust　两个计数都能继续增长。 */
void oslab_judge_lab_7_case_sched_rr_Rust_testcase(void);
/** @brief SCHED-03 · sched.sleep　A 记录起始时间再睡眠，B 在 A 睡着时继续计算。 */
void oslab_judge_lab_7_case_sched_sleep_testcase(void);
/** @brief SCHED-03 · C　A 睡眠时 B 开始计算。 */
void oslab_judge_lab_7_case_sched_sleep_C_testcase(void);
/** @brief SCHED-03 · Rust　A 睡眠时 B 开始计算。 */
void oslab_judge_lab_7_case_sched_sleep_Rust_testcase(void);
/** @brief SCHED-04 · sched.idle　只留下一个睡眠任务，等满 200 毫秒才能醒来。 */
void oslab_judge_lab_7_case_sched_idle_testcase(void);
/** @brief SCHED-04 · C　最后一个睡眠任务到期。 */
void oslab_judge_lab_7_case_sched_idle_C_testcase(void);
/** @brief SCHED-04 · Rust　最后一个睡眠任务到期。 */
void oslab_judge_lab_7_case_sched_idle_Rust_testcase(void);
/** @brief SCHED-05 · sched.input-wait　A 等输入时先等到 B 退出，再送入 q。A 的四字节读取只返回一个字节。 */
void oslab_judge_lab_7_case_sched_input_wait_testcase(void);
/** @brief SCHED-05 · C　先等 B 退出，再给 A 一个 q。 */
void oslab_judge_lab_7_case_sched_input_wait_C_testcase(void);
/** @brief SCHED-05 · Rust　先等 B 退出，再给 A 一个 q。 */
void oslab_judge_lab_7_case_sched_input_wait_Rust_testcase(void);
/** @brief SCHED-06 · sched.isolation　A、B 的计数放在同一虚拟地址，查表时应找到两张不同的物理页。 */
void oslab_judge_lab_7_case_sched_isolation_testcase(void);
/** @brief SCHED-06 · C　相同地址里的两份计数。 */
void oslab_judge_lab_7_case_sched_isolation_C_testcase(void);
/** @brief SCHED-06 · Rust　相同地址里的两份计数。 */
void oslab_judge_lab_7_case_sched_isolation_Rust_testcase(void);
/** @brief SCHED-07 · sched.reclaim　改写原参数缓冲区，两任务仍拿到各自的四个参数。退出值低八位都是 23，回收后用旧任务号再查应得 -2。 */
void oslab_judge_lab_7_case_sched_reclaim_testcase(void);
/** @brief SCHED-07 · C　启动参数、退出值和回收后的任务号。 */
void oslab_judge_lab_7_case_sched_reclaim_C_testcase(void);
/** @brief SCHED-07 · Rust　启动参数、退出值和回收后的任务号。 */
void oslab_judge_lab_7_case_sched_reclaim_Rust_testcase(void);
/** @} */

/** @name 实验八　消息队列
 * @{ */
/** @brief 先实现普通队列。涉及子任务的完成通知留到实验十。 */
void oslab_judge_lab_8_testcase(void);

/** @brief 收发普通消息。队列满、接收地址无效和接收者睡眠时都要保持消息顺序。 */
void oslab_judge_lab_8_group_message_queue_testcase(void);
/** @brief 只跑本组的 C 用户程序。 */
void oslab_judge_lab_8_group_message_queue_c_testcase(void);
/** @brief 只跑本组的 Rust 用户程序。 */
void oslab_judge_lab_8_group_message_queue_rust_testcase(void);
/** @brief MQ-01 · mq.fifo　先后接收 A、B、C 和内核的 64 字节，逐条核对来源和载荷。 */
void oslab_judge_lab_8_case_mq_fifo_testcase(void);
/** @brief MQ-01 · C　三个发送者和一条内核消息。 */
void oslab_judge_lab_8_case_mq_fifo_c_testcase(void);
/** @brief MQ-01 · Rust　三个发送者和一条内核消息。 */
void oslab_judge_lab_8_case_mq_fifo_rust_testcase(void);
/** @brief MQ-02 · mq.capacity　第 17 次创建返回 -28。满队列发送返回 -11。取走一部分，再发消息检查顺序。 */
void oslab_judge_lab_8_case_mq_capacity_testcase(void);
/** @brief MQ-02 · C　用完队列槽，再让队尾绕回开头。 */
void oslab_judge_lab_8_case_mq_capacity_c_testcase(void);
/** @brief MQ-02 · Rust　用完队列槽，再让队尾绕回开头。 */
void oslab_judge_lab_8_case_mq_capacity_rust_testcase(void);
/** @brief MQ-03 · mq.competing-receivers　让两个任务先等待，再发 A 和 B。两人各收一条，谁先收到 A 都可以。 */
void oslab_judge_lab_8_case_mq_competing_receivers_testcase(void);
/** @brief MQ-03 · C　两个接收者竞争 A 和 B。 */
void oslab_judge_lab_8_case_mq_competing_receivers_c_testcase(void);
/** @brief MQ-03 · Rust　两个接收者竞争 A 和 B。 */
void oslab_judge_lab_8_case_mq_competing_receivers_rust_testcase(void);
/** @brief MQ-04 · mq.bad-pointer　坏地址不能改写栈顶的八个字节。换用完整的缓冲区，仍能先后读到 A 和 B。 */
void oslab_judge_lab_8_case_mq_bad_pointer_testcase(void);
/** @brief MQ-04 · C　接收区只有前 8 字节可写。 */
void oslab_judge_lab_8_case_mq_bad_pointer_c_testcase(void);
/** @brief MQ-04 · Rust　接收区只有前 8 字节可写。 */
void oslab_judge_lab_8_case_mq_bad_pointer_rust_testcase(void);
/** @brief MQ-05 · mq.delete-waiters　删队列后两个等待者都应得 -43。新队列里的 X 留给新读者。 */
void oslab_judge_lab_8_case_mq_delete_waiters_testcase(void);
/** @brief MQ-05 · C　删除空队列，立即复用同一个槽。 */
void oslab_judge_lab_8_case_mq_delete_waiters_c_testcase(void);
/** @brief MQ-05 · Rust　删除空队列，立即复用同一个槽。 */
void oslab_judge_lab_8_case_mq_delete_waiters_rust_testcase(void);
/** @brief MQ-06 · mq.owner-exit　所有者已经退出，等待者得 -43。用退出者的编号建队、发消息或删队都应得 -22。 */
void oslab_judge_lab_8_case_mq_owner_exit_testcase(void);
/** @brief MQ-06 · C　退出后暂时不回收任务。 */
void oslab_judge_lab_8_case_mq_owner_exit_c_testcase(void);
/** @brief MQ-06 · Rust　退出后暂时不回收任务。 */
void oslab_judge_lab_8_case_mq_owner_exit_rust_testcase(void);
/** @} */

/** @name 实验九　MiniFS 文件系统
 * @{ */
/** @brief 先卸载自己试用的镜像。这个入口只运行实验九的 35 项基础用例，选做另有入口。 */
void oslab_judge_lab_9_testcase(void);

/** @brief 用八个无参用户程序检查创建、读写和删除文件。 */
void oslab_judge_lab_9_group_minifs_testcase(void);
/** @brief FILE-01 · create-delete　创建 new，试重名、读空文件、删除和再次读取，最后重建同名文件。 */
void oslab_judge_lab_9_case_create_delete_testcase(void);
/** @brief FILE-02 · capacity　用完普通槽以后再创建，即使还有大槽空着也要返回 -28。 */
void oslab_judge_lab_9_case_capacity_testcase(void);
/** @brief FILE-03 · overwrite　把 seed 从 abc 覆盖为 xyz，再覆盖为空，三次读取的长度分别为 3、3、0。 */
void oslab_judge_lab_9_case_overwrite_testcase(void);
/** @brief FILE-04 · short-read　读三字节文件，先给两字节的缓冲区，应返回 -90，目的区不变。 */
void oslab_judge_lab_9_case_short_read_testcase(void);
/** @brief FILE-05 · bad-read-pointer　只检查实际文件长度。最后一个字节写不到时，整个目的区都应保持原样。 */
void oslab_judge_lab_9_case_bad_read_pointer_testcase(void);
/** @brief FILE-06 · bad-write-pointer　第三个源字节读不到，写入失败后仍能读回 abc。 */
void oslab_judge_lab_9_case_bad_write_pointer_testcase(void);
/** @brief FILE-07 · oversized-write　同时超过槽容量和使用无效地址，先报 -27，原内容保持不变。 */
void oslab_judge_lab_9_case_oversized_write_testcase(void);
/** @brief FILE-08 · bad-names　试空名、斜杠、49 字节名称，再区分前 47 字节相同的两个文件。 */
void oslab_judge_lab_9_case_bad_names_testcase(void);
/** @brief 只调用挂载、查找和卸载。先换到合法镜像，再逐一尝试 25 张损坏的镜像。 */
void oslab_judge_lab_9_group_mount_testcase(void);
/** @brief MINIFS-ROOT-01 · replace-root　不卸载就挂上从奇数地址开始的新镜像。槽大小不同，seed 从 abc 换成 xyz。卸载后应查不到 seed。 */
void oslab_judge_lab_9_case_replace_root_testcase(void);
/** @brief MINIFS-IMAGE-01 · bad-magic　改掉偏移 0 的第一个字节，拒绝这张镜像。 */
void oslab_judge_lab_9_case_bad_magic_testcase(void);
/** @brief MINIFS-IMAGE-02 · bad-version　版本改为 3，应保留原先挂载的镜像。 */
void oslab_judge_lab_9_case_bad_version_testcase(void);
/** @brief MINIFS-IMAGE-03 · bad-header-size　偏移 10 处的头长度不再是 64 字节，挂载应失败。 */
void oslab_judge_lab_9_case_bad_header_size_testcase(void);
/** @brief MINIFS-IMAGE-04 · bad-entry-size　偏移 12 处的目录项长度不再是 64 字节，挂载应失败。 */
void oslab_judge_lab_9_case_bad_entry_size_testcase(void);
/** @brief MINIFS-IMAGE-05 · bad-name-width　名字字段的宽度不再是 48 字节，挂载应失败。 */
void oslab_judge_lab_9_case_bad_name_width_testcase(void);
/** @brief MINIFS-IMAGE-06 · bad-entry-count　目录项数改为 0，挂载应失败。 */
void oslab_judge_lab_9_case_bad_entry_count_testcase(void);
/** @brief MINIFS-IMAGE-07 · bad-slot-size　普通槽容量改为 4097 字节，挂载应失败。 */
void oslab_judge_lab_9_case_bad_slot_size_testcase(void);
/** @brief MINIFS-IMAGE-08 · bad-table-offset　目录表没有紧跟镜像头，挂载应失败。 */
void oslab_judge_lab_9_case_bad_table_offset_testcase(void);
/** @brief MINIFS-IMAGE-09 · bad-data-offset　数据区起点与对齐后的目录表末端不符，挂载应失败。 */
void oslab_judge_lab_9_case_bad_data_offset_testcase(void);
/** @brief MINIFS-IMAGE-10 · bad-image-size　声明的总长度与实际字节数不符，挂载应失败。 */
void oslab_judge_lab_9_case_bad_image_size_testcase(void);
/** @brief MINIFS-IMAGE-11 · bad-flags　偏移 48 处出现未定义的标志，挂载应失败。 */
void oslab_judge_lab_9_case_bad_flags_testcase(void);
/** @brief MINIFS-IMAGE-12 · header-reserved　第一处保留字段的首字节改成 1，挂载应失败。 */
void oslab_judge_lab_9_case_header_reserved_testcase(void);
/** @brief MINIFS-IMAGE-13 · header-reserved1　第二处保留字段的首字节改成 1，挂载应失败。 */
void oslab_judge_lab_9_case_header_reserved1_testcase(void);
/** @brief MINIFS-IMAGE-14 · entry-state　只允许空闲和已用两种状态。将状态改为 2，挂载应失败。 */
void oslab_judge_lab_9_case_entry_state_testcase(void);
/** @brief MINIFS-IMAGE-15 · entry-name-length　已占用目录项的名字长度为零，挂载应失败。 */
void oslab_judge_lab_9_case_entry_name_length_testcase(void);
/** @brief MINIFS-IMAGE-16 · entry-reserved　目录项的保留字节改为 1，挂载应失败。 */
void oslab_judge_lab_9_case_entry_reserved_testcase(void);
/** @brief MINIFS-IMAGE-17 · file-too-large　文件长度比所在槽的容量大 1，挂载应失败。 */
void oslab_judge_lab_9_case_file_too_large_testcase(void);
/** @brief MINIFS-IMAGE-18 · invalid-name-byte　文件名的第一个字节改成斜杠，挂载应失败。 */
void oslab_judge_lab_9_case_invalid_name_byte_testcase(void);
/** @brief MINIFS-IMAGE-19 · name-tail　名字 seed 后面还有非零字节，挂载应失败。 */
void oslab_judge_lab_9_case_name_tail_testcase(void);
/** @brief MINIFS-IMAGE-20 · entry-reserved1　修改偏移 120 处的字节，使槽起点不再按页对齐，挂载应失败。 */
void oslab_judge_lab_9_case_entry_reserved1_testcase(void);
/** @brief MINIFS-IMAGE-21 · free-entry-nonzero　空闲目录项的前 56 字节没有清零，挂载应失败。 */
void oslab_judge_lab_9_case_free_entry_nonzero_testcase(void);
/** @brief MINIFS-IMAGE-22 · alignment-padding　目录和数据区之间的第一个填充字节改成 1，挂载应失败。 */
void oslab_judge_lab_9_case_alignment_padding_testcase(void);
/** @brief MINIFS-IMAGE-23 · duplicate-name　保留两个不同的数据槽，把第二个文件改成与第一个同名，挂载应失败。 */
void oslab_judge_lab_9_case_duplicate_name_testcase(void);
/** @brief MINIFS-IMAGE-24 · truncated-image　截去镜像最后一个字节，最后一个槽不再完整，挂载应失败。 */
void oslab_judge_lab_9_case_truncated_image_testcase(void);
/** @brief MINIFS-IMAGE-25 · trailing-image　在最后一个槽后补一个零，挂载仍应失败。 */
void oslab_judge_lab_9_case_trailing_image_testcase(void);

/** @brief 运行 Rust 文件程序，写入、读取、清空并删除同一个文件。 */
void oslab_judge_lab_9_group_minifs_interop_testcase(void);
/** @brief FILE-09 · Rust-wrapper-roundtrip　写入四字节的 RUST，读回后把文件清空，再删除并确认找不到它。 */
void oslab_judge_lab_9_case_Rust_wrapper_roundtrip_testcase(void);

/** @brief 选做。准备好实验七的参数栈并卸载自己的镜像，单独调用本入口运行 11 项。 */
void oslab_judge_lab_9_group_extensions_testcase(void);
/** @brief STAT-01 · stat.info　查询 seed 和长名空文件，检查实际长度、完整名称和未用字节。 */
void oslab_judge_lab_9_case_stat_info_testcase(void);
/** @brief STAT-02 · stat.errors　依次试大小写不同的名称、非法名称和不可用的地址，失败时输出区不变。 */
void oslab_judge_lab_9_case_stat_errors_testcase(void);
/** @brief DIR-01 · dir.first　从游标 0 取得 seed，返回 1，文件长度为 3。 */
void oslab_judge_lab_9_case_dir_first_testcase(void);
/** @brief DIR-02 · dir.holes　从游标 1 跳过空槽，读到长名空文件，再用返回值继续找到 Notes。 */
void oslab_judge_lab_9_case_dir_holes_testcase(void);
/** @brief DIR-03 · dir.end　5 个槽中最后一槽为空。游标 4 和 5 返回 0，6 和 UINT64_MAX 返回 -22。 */
void oslab_judge_lab_9_case_dir_end_testcase(void);
/** @brief DIR-04 · dir.empty　从游标 0 读空目录返回 0，卸载后再读返回 -2，两次均不写输出。 */
void oslab_judge_lab_9_case_dir_empty_testcase(void);
/** @brief DIR-05 · dir.output　给空地址和仅剩 8 字节的输出区，均返回 -14，前 8 字节不变。 */
void oslab_judge_lab_9_case_dir_output_testcase(void);
/** @brief RENAME-01 · rename.in-place　把 seed 改为 x，旧名失效，新名读到 abc，槽号、容量及内容不变。 */
void oslab_judge_lab_9_case_rename_in_place_testcase(void);
/** @brief RENAME-02 · rename.same　把已有文件改为原名成功。不存在的文件即使两名相同也返回 -2。 */
void oslab_judge_lab_9_case_rename_same_testcase(void);
/** @brief RENAME-03 · rename.conflict　试着把 seed 改成已有的 Notes，再试缺失的源文件，原目录和内容不变。 */
void oslab_judge_lab_9_case_rename_conflict_testcase(void);
/** @brief RENAME-04 · rename.names　分别给原名和新名传入非法长度、字符和地址。源文件不存在时也先检查新名。 */
void oslab_judge_lab_9_case_rename_names_testcase(void);
/** @} */

/** @name 实验十　从 shell 启动前台程序
 * @{ */
/** @brief 需要参数栈、spawn 和子任务完成通知。先运行测试，等它返回后再挂载课程盘启动 shell。 */
void oslab_judge_lab_10_testcase(void);

/** @brief 检查参数个数、编码和地址。参数传错以后，父任务还要能再次启动程序。 */
void oslab_judge_lab_10_group_app_abi_testcase(void);
/** @brief APP-ABI-02 · app-abi.argv-completion　依次试参数个数、格式、UTF-8 和地址错误。改用合法参数，原队列仍能等到子任务退出。 */
void oslab_judge_lab_10_case_app_abi_argv_completion_testcase(void);
/** @brief APP-ABI-03 · app-abi.foreground-byte　读错描述符得 -9。从标准输入读一个 X 再输出，末尾不能多出换行。 */
void oslab_judge_lab_10_case_app_abi_foreground_byte_testcase(void);

/** @brief 把参数复制到子任务的新栈上，再从父任务检查退出结果。 */
void oslab_judge_lab_10_group_spawn_testcase(void);
/** @brief SPAWN-01 · spawn.multi-argv　启动程序时保留空串和空格，检查第 32 项及第 4096 个字节。 */
void oslab_judge_lab_10_case_spawn_multi_argv_testcase(void);
/** @brief SPAWN-02 · spawn.queue-owner　子任务借用父任务的另一条队列启动程序，应得 -1。两条队列之后仍能收发消息。 */
void oslab_judge_lab_10_case_spawn_queue_owner_testcase(void);
/** @brief SPAWN-03 · spawn.queue-empty　队列里还留着 n，启动应返回 -16，并保留这条消息。 */
void oslab_judge_lab_10_case_spawn_queue_empty_testcase(void);
/** @brief SPAWN-04 · spawn.queue-unbound　第一次启动的关联还在。用原队列和备用队列再次启动，都应得 -16。 */
void oslab_judge_lab_10_case_spawn_queue_unbound_testcase(void);
/** @brief SPAWN-05 · spawn.reserved-send　完成队列还在等通知，普通发送应返回 -16，不能占用通知的位置。 */
void oslab_judge_lab_10_case_spawn_reserved_send_testcase(void);
/** @brief SPAWN-06 · spawn.repeated-foreground　依次等到两个不同的子任务退出，再收发 n，不能多出一条旧通知。 */
void oslab_judge_lab_10_case_spawn_repeated_foreground_testcase(void);

/** @brief 用普通队列接收完成通知。试一次接收失败，再试提前删除队列。 */
void oslab_judge_lab_10_group_completion_testcase(void);
/** @brief 只跑本组的 C 用户程序。 */
void oslab_judge_lab_10_group_completion_c_testcase(void);
/** @brief 只跑本组的 Rust 用户程序。 */
void oslab_judge_lab_10_group_completion_rust_testcase(void);
/** @brief MQ-07 · mq.completion-reservation　先用坏地址接收，再读出已回收子任务的唯一一条通知，状态为 23。领完才能发送普通消息。 */
void oslab_judge_lab_10_case_mq_completion_reservation_testcase(void);
/** @brief MQ-07 · C　回收子任务后再领取通知。 */
void oslab_judge_lab_10_case_mq_completion_reservation_c_testcase(void);
/** @brief MQ-07 · Rust　回收子任务后再领取通知。 */
void oslab_judge_lab_10_case_mq_completion_reservation_rust_testcase(void);
/** @brief MQ-08 · mq.completion-cancel　子任务运行时删掉完成队列。重建后仍能装下 16 条普通消息，没有混进旧通知。 */
void oslab_judge_lab_10_case_mq_completion_cancel_testcase(void);
/** @brief MQ-08 · C　父任务删除队列，子任务继续执行。 */
void oslab_judge_lab_10_case_mq_completion_cancel_c_testcase(void);
/** @brief MQ-08 · Rust　父任务删除队列，子任务继续执行。 */
void oslab_judge_lab_10_case_mq_completion_cancel_rust_testcase(void);
/** @} */

/** @name 实验十一　运行应用、出错恢复和资源回收
 * @{ */
/** @brief 先让 shell 能退出并回收前台任务。随后会在同一次开机中反复启动应用。 */
void oslab_judge_lab_11_testcase(void);

/** @brief 让 C 任务计数、Rust 任务定时输出，检查抢占和同址隔离。 */
void oslab_judge_lab_11_group_concurrency_testcase(void);
/** @brief CONCURRENT-01 · scheduler.concurrent-isolation　C 一直计数，Rust 在两次睡眠之间输出。两边都要有进展，写入同一虚拟地址互不影响。 */
void oslab_judge_lab_11_case_scheduler_concurrent_isolation_testcase(void);

/** @brief 交错执行创建、退出、删除队列和接收通知，检查回收时机。 */
void oslab_judge_lab_11_group_lifecycle_testcase(void);
/** @brief LIFECYCLE-01 · lifecycle.repeated-spawn　第八个子任务先退出再接收。九个任务号各不相同，每次恰好收到一条通知。 */
void oslab_judge_lab_11_case_lifecycle_repeated_spawn_testcase(void);
/** @brief LIFECYCLE-02 · lifecycle.early-exit　先后改变正常退出和异常终止的顺序，分别核对通知里的任务号、状态和原因。 */
void oslab_judge_lab_11_case_lifecycle_early_exit_testcase(void);
/** @brief LIFECYCLE-03 · lifecycle.delete-cancel　原读取返回 -9，父任务读到 x，子任务仍能继续到退出。 */
void oslab_judge_lab_11_case_lifecycle_delete_cancel_testcase(void);
/** @brief LIFECYCLE-04 · lifecycle.owner-exit　父任务退出后，子任务仍能等到 k。新建的队列不收到旧通知。 */
void oslab_judge_lab_11_case_lifecycle_owner_exit_testcase(void);
/** @brief LIFECYCLE-05 · lifecycle.resource-baseline　反复启动、删队列和所有者退出后，比较可分配的页、任务和队列数量。 */
void oslab_judge_lab_11_case_lifecycle_resource_baseline_testcase(void);

/** @brief 通过 shell 在编辑器里改文件，再用 cat 读回来。 */
void oslab_judge_lab_11_group_shell_file_testcase(void);
/** @brief SHELL-FILE-01 · shell.file-roundtrip　在同一内核上检查三次编辑会话，核对终端重绘和 cat 读回的每个字节。 */
void oslab_judge_lab_11_case_shell_file_roundtrip_testcase(void);

/** @brief 输入不存在的命令，或让装入和运行失败，观察 shell 还能否继续接收命令。 */
void oslab_judge_lab_11_group_shell_recovery_testcase(void);
/** @brief SHELL-RECOVERY-01 · shell.recovery.missing-file　输入 missing，启动返回 -2，shell 接着读命令。 */
void oslab_judge_lab_11_case_shell_recovery_missing_file_testcase(void);
/** @brief SHELL-RECOVERY-02 · shell.recovery.bad-elf　输入 badelf，装载返回 -8，不能创建子任务。下一次提示符仍应出现。 */
void oslab_judge_lab_11_case_shell_recovery_bad_elf_testcase(void);
/** @brief SHELL-RECOVERY-03 · shell.recovery.memory-exhaustion　取走所有普通页后启动返回 -12。归还页后能用原来的完成队列再次启动。 */
void oslab_judge_lab_11_case_shell_recovery_memory_exhaustion_testcase(void);
/** @brief SHELL-RECOVERY-04 · shell.recovery.task-trap　等到状态 -1、原因 2 的通知，shell 重新取得输入。 */
void oslab_judge_lab_11_case_shell_recovery_task_trap_testcase(void);

/** @brief 让同一个 shell 连续启动程序，再检查任务号、队列和可用页数。 */
void oslab_judge_lab_11_group_soak_testcase(void);
/** @brief SOAK-01 · soak.exhaustion-rollback-and-recovery　创建失败不留下通知。归还页后应能完成八轮，收齐 2048 条记录。 */
void oslab_judge_lab_11_case_soak_exhaustion_rollback_and_recovery_testcase(void);
/** @brief SOAK-02 · soak.repeated-c　每轮启动 256 个子任务。核对四轮的退出值、通知数和 1024 个不同的任务号。 */
void oslab_judge_lab_11_case_soak_repeated_c_testcase(void);
/** @brief SOAK-03 · soak.repeated-rust　用 Rust 连跑四轮，核对完成通知、任务号和队列删除，四个父任务都以 0 退出。 */
void oslab_judge_lab_11_case_soak_repeated_rust_testcase(void);
/** @brief SOAK-04 · soak.missing-entry-recovery　找不到程序时没有子任务。cat 找不到文件时已有子任务，并以 1 退出。 */
void oslab_judge_lab_11_case_soak_missing_entry_recovery_testcase(void);
/** @brief SOAK-05 · soak.same-run-resource-baseline　保持同一个 shell 和队列，比较 2048 次启动前后的资源数。最后回收 shell，再核对所有普通页。 */
void oslab_judge_lab_11_case_soak_same_run_resource_baseline_testcase(void);
/** @} */

/** @name 实验十二　图形、按键与 mGBA
 * @{ */
/** @brief 选做。准备好 DMA、显示、按键和前台应用，给测试留下空闲的 GPU。 */
void oslab_judge_lab_12_testcase(void);

/** @brief 申请、固定、解除固定和释放缓冲区。检查设备能看到的字节范围。 */
void oslab_judge_lab_12_group_dma_testcase(void);
/** @brief DMA-01 · graphics.dma.alignment-translation-oom　申请 4097 字节，查询跨页地址，耗尽后重试。归还再申请，旧租约不能继续用。 */
void oslab_judge_lab_12_case_graphics_dma_alignment_translation_oom_testcase(void);
/** @brief DMA-02 · graphics.dma.device-completion-reuse　显示蓝帧期间不能归还设备还在访问的页。再试页耗尽时提交图像，归还页后重试。 */
void oslab_judge_lab_12_case_graphics_dma_device_completion_reuse_testcase(void);

/** @brief 试无效帧、很窄的画面和边界像素，观察哪一帧留在屏幕上。 */
void oslab_judge_lab_12_group_frame_boundaries_testcase(void);
/** @brief FRAME-05 · graphics.frame.invalid-format　宽、高和长度不变，仅将 BGRA8888 改成不支持的格式 2，应报参数错误。 */
void oslab_judge_lab_12_case_graphics_frame_invalid_format_testcase(void);
/** @brief FRAME-06 · graphics.frame.short-length　64 行 64 列只给 16383 字节，不能自行补齐。 */
void oslab_judge_lab_12_case_graphics_frame_short_length_testcase(void);
/** @brief FRAME-07 · graphics.frame.long-length　64 行 64 列给 16385 字节，应先拒绝错误长度，不读多余的字节。 */
void oslab_judge_lab_12_case_graphics_frame_long_length_testcase(void);
/** @brief FRAME-08 · graphics.frame.zero-width　提交宽 0、高 1 的图像，应报参数错误，不能当作清屏。 */
void oslab_judge_lab_12_case_graphics_frame_zero_width_testcase(void);
/** @brief FRAME-09 · graphics.frame.zero-height　提交宽 1、高 0 的图像，即使字节数也为零，仍应报参数错误。 */
void oslab_judge_lab_12_case_graphics_frame_zero_height_testcase(void);
/** @brief FRAME-10 · graphics.frame.width-over-max　长度符合宽高，宽度却比上限 1280 多一列，应报参数错误。 */
void oslab_judge_lab_12_case_graphics_frame_width_over_max_testcase(void);
/** @brief FRAME-11 · graphics.frame.height-over-max　长度符合宽高，高度却比上限 720 多一行，应报参数错误。 */
void oslab_judge_lab_12_case_graphics_frame_height_over_max_testcase(void);
/** @brief FRAME-12 · graphics.frame.unmapped-range　先显示蓝帧，再试整帧越界、最后一个像素越界和地址溢出。原画面不变。 */
void oslab_judge_lab_12_case_graphics_frame_unmapped_range_testcase(void);

/** @brief 让用户程序画图、读取按键并检查输入溢出。 */
void oslab_judge_lab_12_group_graphics_workloads_testcase(void);
/** @brief FRAME-01 · graphics.frame.solid-copy　提交成功立刻把数组涂红，屏幕的 4096 个像素仍应全蓝。 */
void oslab_judge_lab_12_case_graphics_frame_solid_copy_testcase(void);
/** @brief FRAME-02 · graphics.frame.checkerboard　左上角是黑色，每隔八个像素换色。逐个检查位置和颜色。 */
void oslab_judge_lab_12_case_graphics_frame_checkerboard_testcase(void);
/** @brief FRAME-03 · graphics.frame.minimum　先显示一个紫色像素，再看驱动怎样用最后一列和最后一行补足 16 个像素。 */
void oslab_judge_lab_12_case_graphics_frame_minimum_testcase(void);
/** @brief FRAME-04 · graphics.frame.maximum-border　上下两边红蓝，左右两边绿白。角点按上下边取色，并检查内部全部像素。 */
void oslab_judge_lab_12_case_graphics_frame_maximum_border_testcase(void);
/** @brief INPUT-01 · graphics.input.empty　空读应立即返回。反复读取时，同伴仍能做完 32 次睡眠。 */
void oslab_judge_lab_12_case_graphics_input_empty_testcase(void);
/** @brief INPUT-02 · graphics.input.keyboard-a-press-release　写入失败保留按键。请求一条不拆组，换足够大的缓冲区能读到按下和松开。 */
void oslab_judge_lab_12_case_graphics_input_keyboard_a_press_release_testcase(void);
/** @brief INPUT-03 · graphics.input.overflow-recover　满队列再来一组，先读到丢弃 66 条的标记，随后仍能收取三组更新。 */
void oslab_judge_lab_12_case_graphics_input_overflow_recover_testcase(void);

/** @brief 用测试 ROM 运行 50 帧，核对画面并检查退出后归还的资源。 */
void oslab_judge_lab_12_group_mgba_testcase(void);
/** @brief MGBA-01 · graphics.mgba.rom-load-display-input　运行测试 ROM，确认第 16、32、48 帧依次为蓝、红、蓝。第 50 帧结束后检查回收。 */
void oslab_judge_lab_12_case_graphics_mgba_rom_load_display_input_testcase(void);
/** @} */

#endif
