/** @file
 * @brief OpenSBI 从物理入口 _start 交出控制权，最后一条 call 进入 oslab_main。
 *
 * 初读时可以沿三处标号往下看。
 *   _start                  先借一页做临时栈。
 *   oslab_boot_after_entry  填写 Sv39 页表，开启分页，跳到高半区。
 *   oslab_boot_after_paging 换正式栈，设置早期异常入口，清 BSS，初始化内核堆。
 *
 * 同一段代码有两个地址。链接器用高半区的虚拟地址排布，固件从较低的物理地址
 * 进入。跳到高半区之前使用相对 PC 的地址，这样不用先建立页表就能找到本镜像的符号。
 */

/* 终端里“框架启动”的字来自固件的 DBCN Console Write Byte。
 * 此时还用不上实验一的串口函数。这里甚至可以在设置 sp 以前打印，
 * 因为 lla 用 PC 寻址，a3 留着返回地址，整个过程都不用栈。
 * https://github.com/riscv-non-isa/riscv-sbi-doc/blob/master/src/ext-debug-console.adoc
 */
.macro OSLAB_BOOT_LOG message
    .option push
    .option norelax
    lla a2, \message
    lla a3, .Loslab_boot_puts
    jalr a3, 0(a3)
    .option pop
.endm

/* 物理入口。临时栈按 16 字节对齐，分页以后还会换一次栈。 */
.section .text.entry,"ax",@progbits
.balign 4
.globl _start
.globl __kernel_entry
.type _start,@function
/** @brief 固件从物理入口进入。_start 与 __kernel_entry 指向同一条指令。
 * a0 为启动硬件线程号，a1 为设备树物理地址。栈还未就绪，不能直接调用普通函数。
 */
_start:
__kernel_entry:
  OSLAB_BOOT_LOG .Lboot_log_entry
  la sp, __boot_temp_stack_top
  andi sp, sp, -16
.globl __boot_entry_stack_ready
__boot_entry_stack_ready:
  OSLAB_BOOT_LOG .Lboot_log_stack

  jal zero, oslab_boot_after_entry
.size _start, .-_start

/* 每张表有 512 项，每项 8 字节。L0 叶子映射 4 KiB，L1 叶子映射 2 MiB。 */
    .equ OSLAB_PAGE_SIZE,              4096  /* 普通页长 4096 字节。分配下一级页表也按这个步长前进。 */
    .equ OSLAB_PTE_V,                  0x001  /* 第 0 位，有效。只置这一位的表项指向下一级页表。 */
    .equ OSLAB_PTE_R,                  0x002  /* 第 1 位，允许从映射的页面读数据。 */
    .equ OSLAB_PTE_W,                  0x004  /* 第 2 位，允许写入。可写映射还要同时允许读取。 */
    .equ OSLAB_PTE_X,                  0x008  /* 第 3 位，允许处理器从本页取指。 */
    .equ OSLAB_PTE_A,                  0x040  /* 第 6 位，已访问。启动阶段直接置位，不依赖缺页处理程序。 */
    .equ OSLAB_PTE_D,                  0x080  /* 第 7 位，脏页标志。对启动时允许写入的页预先置位。 */

    /* 启动页表提前置 A，可写页再置 D。此时还没有能处理缺页的内核。 */
    .equ OSLAB_PTE_R_ONLY,             0x043  /* V、R、A。适合常量等只读数据，不允许写入或执行。 */
    .equ OSLAB_PTE_RX,                 0x04b  /* V、R、X、A。内核代码可读可执行，不可写。 */
    .equ OSLAB_PTE_RW,                 0x0c7  /* V、R、W、A、D。栈和可写数据不需要取指权限。 */

    .equ OSLAB_SATP_MODE_SV39,         8  /* 写入 satp 的第 63 至 60 位，值 8 选择 Sv39 三级页表。 */
    .equ OSLAB_DESCRIPTOR_BYTES,       40  /* 一条映射描述符有五个双字。下一项就在 40 字节之后。 */
    .equ OSLAB_LEAF_SHIFT_4K,          12  /* 4 KiB 叶项保留 12 位页内偏移，从最下一级页表取得。 */
    .equ OSLAB_LEAF_SHIFT_2M,          21  /* 2 MiB 叶项保留 21 位页内偏移，地址翻译在中间级结束。 */
    .equ OSLAB_LARGE_PAGE_SIZE,        0x00200000  /* 一次大页映射覆盖的字节数。虚拟起点和物理起点都必须按它对齐。 */

    .section .text.physical_entry,"ax",@progbits
    .option push
    .option norelax
    .option norvc
    .balign 4
    .globl oslab_boot_after_entry
    .type oslab_boot_after_entry, @function
/** @brief 临时栈已就绪。按链接脚本的描述符逐段建表，再写 satp。
 * 成功后以高地址继续取指。描述符非法或表空间不够时打印失败消息并停留在这里。
 */
oslab_boot_after_entry:

    /* s0 指向根页表。此处的 lla 得到物理地址，无需再减 DIRECT_MAP_OFFSET。
     * 把预留的 64 KiB 全部清零后，s1 指向根页之后的第一张空闲页。 */
    lla   s0, __boot_page_tables_start
    lla   t0, __boot_page_tables_end
    mv    t1, s0
.Lzero_tables:
    sd    zero, 0(t1)
    addi  t1, t1, 8
    bltu  t1, t0, .Lzero_tables
    OSLAB_BOOT_LOG .Lboot_log_zero
    li    t0, OSLAB_PAGE_SIZE
    add   s1, s0, t0
    lla   s2, __oslab_boot_map_begin
    lla   s3, __oslab_boot_map_end

/* tools/page_table.py 读取本次链接的 PT_LOAD，生成 page_table_map.S。
 * s2 指向一条 40 字节的描述符，s3 指向整张表的末尾。 */
.Lnext_descriptor:
    bgeu  s2, s3, .Lactivate_sv39
    ld    s4, 0(s2)       /* 虚拟起址 */
    ld    s5, 8(s2)       /* 物理起址 */
    ld    s6, 16(s2)      /* 虚拟结束地址，不含该地址 */
    ld    s7, 24(s2)      /* 叶子权限和 A、D 位 */
    ld    s8, 32(s2)      /* 最大页内偏移位数，取 12 或 21 */
    li    t0, OSLAB_LEAF_SHIFT_4K
    beq   s8, t0, .Lmax_leaf_shift_valid
    li    t0, OSLAB_LEAF_SHIFT_2M
    bne   s8, t0, .Lmapping_failure
.Lmax_leaf_shift_valid:
/* s4 和 s5 分别跟踪虚拟地址和物理地址，s9 是本轮要映射的长度。 */
.Lmap_range:
    bgeu  s4, s6, .Ldescriptor_done
    /* 两个地址已经按 4 KiB 对齐。只有它们的第 20 到 12 位也全为零，
     * 剩余长度够 2 MiB，并且描述符允许大页时，才改用 L1 叶子。 */
    li    s9, OSLAB_PAGE_SIZE
    li    t5, OSLAB_LEAF_SHIFT_2M
    bne   s8, t5, .Lselect_leaf_done
    li    t5, OSLAB_LARGE_PAGE_SIZE
    or    t6, s4, s5
    srli  t6, t6, 12
    andi  t6, t6, 0x1ff
    bnez  t6, .Lselect_leaf_done
    sub   t6, s6, s4
    bltu  t6, t5, .Lselect_leaf_done
    mv    s9, t5
.Lselect_leaf_done:

    /* 取 VA 的第 38 到 30 位选根表项。左移 3 位就是该项在表内的字节偏移。 */
    srli  t0, s4, 30
    andi  t0, t0, 511
    slli  t0, t0, 3
    add   t0, s0, t0
    ld    t1, 0(t0)
    bnez  t1, .Lroot_present
    lla   t3, __boot_page_tables_end
    bgeu  s1, t3, .Lmapping_failure
    /* 根表项还空着，分一页给 L1。把物理页号放到 PTE 的第 10 位起，只置 V。 */
    mv    t2, s1
    li    t3, OSLAB_PAGE_SIZE
    add   s1, s1, t3
    srli  t1, t2, 12
    slli  t1, t1, 10
    ori   t1, t1, OSLAB_PTE_V
    sd    t1, 0(t0)
.Lroot_present:
    /* 要继续向下走，表项就不能是叶子。 */
    andi  t2, t1, OSLAB_PTE_R | OSLAB_PTE_W | OSLAB_PTE_X
    bnez  t2, .Lmapping_failure
    srli  t2, t1, 10
    slli  t2, t2, 12
    srli  t0, s4, 21
    andi  t0, t0, 511
    slli  t0, t0, 3
    add   t0, t2, t0  /* 第 29 到 21 位选出的 L1 表项地址。 */
    li    t5, OSLAB_LARGE_PAGE_SIZE
    /* 大页到 L1 为止。若这里已有映射，不能再写一个新叶子覆盖它。 */
    bne   s9, t5, .Lsmall_leaf
    ld    t1, 0(t0)
    bnez  t1, .Lmapping_failure
    srli  t1, s5, 12
    slli  t1, t1, 10
    or    t1, t1, s7
    sd    t1, 0(t0)
    j     .Ladvance_mapping

.Lsmall_leaf:
    ld    t1, 0(t0)
    bnez  t1, .Llevel_zero_present

    /* 工具先列高半区映射，再列恒等映射。内核镜像、栈、堆和启动页表
     * 各自的两种地址指向同一批物理页，权限也相同。因此可以找到高半区
     * 已经建好的 L0 表，直接把同一个表项放进低地址一侧的 L1。
     * 两边的 L1 仍然分开，只有高半区需要的资源就不会跟着出现在低地址。 */
    bne   s4, s5, .Lallocate_level_zero
    lla   t3, __kernel_image_start
    bltu  s4, t3, .Lallocate_level_zero
    lla   t4, __boot_page_tables_end
    bgeu  s4, t4, .Lallocate_level_zero
    lla   t3, .Ldirect_offset
    ld    t3, 0(t3)
    add   t4, s4, t3
    srli  t3, t4, 30
    andi  t3, t3, 511
    slli  t3, t3, 3
    add   t3, s0, t3
    ld    t3, 0(t3)
    beqz  t3, .Lmapping_failure
    andi  t1, t3, OSLAB_PTE_R | OSLAB_PTE_W | OSLAB_PTE_X
    bnez  t1, .Lmapping_failure
    srli  t3, t3, 10
    slli  t3, t3, 12
    srli  t4, t4, 21
    andi  t4, t4, 511
    slli  t4, t4, 3
    add   t3, t3, t4
    ld    t1, 0(t3)
    beqz  t1, .Lmapping_failure
    sd    t1, 0(t0)
    j     .Llevel_zero_present
/* 其余区间需要新的 L0 表。分配之前先核对页表区的右边界。 */
.Lallocate_level_zero:
    lla   t4, __boot_page_tables_end
    bgeu  s1, t4, .Lmapping_failure
    mv    t3, s1
    li    t4, OSLAB_PAGE_SIZE
    add   s1, s1, t4
    srli  t1, t3, 12
    slli  t1, t1, 10
    ori   t1, t1, OSLAB_PTE_V
    sd    t1, 0(t0)
.Llevel_zero_present:
    andi  t3, t1, OSLAB_PTE_R | OSLAB_PTE_W | OSLAB_PTE_X
    bnez  t3, .Lmapping_failure
    srli  t3, t1, 10
    slli  t3, t3, 12
    /* 第 20 到 12 位选 L0 表项。共享表时可能第二次遇到同一页，
     * 这时只有物理页号和权限全部相同，才能接受已有表项。 */
    srli  t0, s4, 12
    andi  t0, t0, 511
    slli  t0, t0, 3
    add   t0, t3, t0
    ld    t1, 0(t0)
    srli  t4, s5, 12
    slli  t4, t4, 10
    or    t4, t4, s7
    beq   t1, t4, .Ladvance_mapping
    bnez  t1, .Lmapping_failure
    sd    t4, 0(t0)

.Ladvance_mapping:
    add   s4, s4, s9
    add   s5, s5, s9
    j     .Lmap_range

.Ldescriptor_done:
    addi  s2, s2, OSLAB_DESCRIPTOR_BYTES
    j     .Lnext_descriptor

.Lactivate_sv39:
    OSLAB_BOOT_LOG .Lboot_log_maps
    lla   t0, __boot_page_tables_end
    bgtu  s1, t0, .Lmapping_failure
    /* satp 的高 4 位选 Sv39，低位填根页表的物理页号，ASID 取 0。 */
    srli  t0, s0, 12
    li    t1, OSLAB_SATP_MODE_SV39
    slli  t1, t1, 60
    or    t0, t0, t1
    sfence.vma zero, zero
    csrw  satp, t0
    sfence.vma zero, zero
    OSLAB_BOOT_LOG .Lboot_log_satp
    /* 写 satp 并不会改变 PC。恒等映射让紧随其后的指令仍能取到。
     * 从 .quad 读出链接时确定的高地址，跳过去以后，PC 才落在高半区。 */
    lla   t0, .Lhigh_target
    ld    t0, 0(t0)
    jalr  zero, 0(t0)

.Lmapping_failure:
    OSLAB_BOOT_LOG .Lboot_log_map_failed

.Lmapping_park:
    wfi
    jal   zero, .Lmapping_park

/* SBI 返回时会改写 a0 和 a1。先把它们留在 s10、s11，
 * 后面的启动代码还要用到 OpenSBI 放在 a1 里的设备树物理地址。
 * a2 按字节遍历 UTF-8 字符串，遇到结尾的 0 就恢复寄存器并返回。 */
.Loslab_boot_puts:
    mv s10, a0
    mv s11, a1
    /* a7 选择 SBI 调试控制台扩展 DBCN，a6 选择逐字节输出。每次 ecall 从 a0 取一个字节。 */
    li a6, 2
    li a7, 0x4442434e
.Loslab_boot_next_byte:
    lbu a0, 0(a2)
    beqz a0, .Loslab_boot_log_done
    ecall
    addi a2, a2, 1
    j .Loslab_boot_next_byte
.Loslab_boot_log_done:
    mv a0, s10
    mv a1, s11
    jalr zero, 0(a3)

    .balign 8
.Lhigh_target:
    .quad oslab_boot_after_paging
.Ldirect_offset:
    .quad DIRECT_MAP_OFFSET

    .option pop
    .size oslab_boot_after_entry, . - oslab_boot_after_entry

/* 现在 PC 在高半区，lla 也就能直接得到正式栈顶的虚拟地址。 */
.section .text.oslab_runtime,"ax",@progbits
    .option push
    .option norelax
    .option norvc
    .balign 4
    .globl oslab_boot_after_paging
    .type oslab_boot_after_paging, @function
/** @brief 在高地址准备正式栈、全局指针和堆，再把控制权交给内核。
 * a1 仍是固件交来的设备树物理地址。切换地址空间不会自动转换寄存器里的地址。
 */
oslab_boot_after_paging:
    OSLAB_BOOT_LOG .Lboot_log_high
    lla   sp, __kernel_stack_top

    /* .option norelax 防止链接器在 gp 还没设好时就用它来寻址。 */
    lla   gp, __global_pointer$
    addi  tp, zero, 0
    OSLAB_BOOT_LOG .Lboot_log_abi

    /* 先让异常有处可去。清空中断源使能位，关闭 sstatus.SIE。
     * 实验三安装自己的入口以后，再按需开放中断。 */
    lla   t0, oslab_early_trap
    csrw  stvec, t0
    csrw  sie, zero
    csrci sstatus, 2
    OSLAB_BOOT_LOG .Lboot_log_bss

    /* 只清链接脚本标出的普通 BSS，已装入的文件和刚建好的页表都要保留。 */
    lla   t0, __bss_start
    lla   t1, __bss_end
.Lclear_bss:
    bgeu  t0, t1, .Lbss_ready
    sb    zero, 0(t0)
    addi  t0, t0, 1
    j     .Lclear_bss

.Lbss_ready:

    /* 下一次函数调用可以改写 a1，先保存设备树物理地址。
     * 启动页表未必映射了设备树，不能在这里直接解引用。 */
    lla   t0, oslab_firmware_dtb_phys
    sd    a1, 0(t0)
    OSLAB_BOOT_LOG .Lboot_log_heap

    /* 堆如果没有建好，oslab_main 里的第一次分配就不可靠。 */
    call  oslab_heap_initialize
    beqz  a0, oslab_heap_init_failed
    OSLAB_BOOT_LOG .Lboot_log_main
    call  oslab_main

    /* 只有违反入口的不返回约定才会走到这里。 */
    .globl oslab_kernel_returned
oslab_kernel_returned:
    OSLAB_BOOT_LOG .Lboot_log_returned
.Lreturned_park:
    wfi
    j     .Lreturned_park

    .globl oslab_heap_init_failed
/** @brief 堆初始化失败，不能再调用可能分配内存的打印函数。沿用无栈的固件日志路径。
 */
oslab_heap_init_failed:
    OSLAB_BOOT_LOG .Lboot_log_heap_failed
.Lheap_failed_park:
    wfi
    j     .Lheap_failed_park
    .size oslab_boot_after_paging, . - oslab_boot_after_paging

    .section .data.oslab_boot,"aw",@progbits
    .balign 8
    .globl oslab_firmware_dtb_phys
    .type oslab_firmware_dtb_phys, @object
/** @brief 保存固件传入的设备树物理地址，占一个双字。读取内容前还要核对对应映射。
 */
oslab_firmware_dtb_phys:
    .quad 0
    .size oslab_firmware_dtb_phys, 8

    .section .text.oslab_runtime,"ax",@progbits
    .balign 4
    .globl oslab_early_trap
    .type oslab_early_trap, @function
/** @brief 正式陷阱入口安装前的故障出口。此时尚不能假定栈和堆可靠，记录后停机等待。
 */
oslab_early_trap:
    /* 此时还没有正式异常处理程序。保留 sepc、scause、stval 供调试。
     * 如果在这里执行 ebreak，下一次异常就会覆盖它们，再回到同一个入口。 */
    OSLAB_BOOT_LOG .Lboot_log_early_trap

.Learly_trap_park:
    wfi
    j     .Learly_trap_park
    .size oslab_early_trap, . - oslab_early_trap
    .option pop

/* 这里先留一页给根表。kernel.ld 预留整个 64 KiB 页表区。 */
.section .boot_page_tables,"aw",@nobits
    .balign 4096
    .space 4096

/* .incbin 在构建时把文件装进内核。ramdisk 可写，测试输入只读。
 * 测试函数由构建工具链接进可执行段。run 和 judge 用同一个 ELF，
 * 菜单选择只影响宿主统计哪些结果。各段的地址、容量见 kernel.ld。 */
#ifdef OSLAB_RAMDISK_PATH
    .section .ramdisk,"aw",@progbits
    .incbin OSLAB_RAMDISK_PATH
#endif
#ifdef OSLAB_TESTCASE_ELF_PATH
    .section .testcase_elf,"a",@progbits
    .incbin OSLAB_TESTCASE_ELF_PATH
#endif

    .section .rodata.oslab_boot_log,"a",@progbits
.Lboot_log_entry:
    .asciz "[框架启动 01] 到达物理入口，准备临时栈。\n"
.Lboot_log_stack:
    .asciz "[框架启动 02] 临时栈已按 16 字节对齐，开始清空页表区。\n"
.Lboot_log_zero:
    .asciz "[框架启动 03] 页表区已清零，开始建立映射。\n"
.Lboot_log_maps:
    .asciz "[框架启动 04] 映射已建好，准备启用 Sv39。\n"
.Lboot_log_satp:
    .asciz "[框架启动 05] Sv39 已启用，下一步跳到高半区。\n"
.Lboot_log_high:
    .asciz "[框架启动 06] 已在高半区执行，准备换用正式内核栈。\n"
.Lboot_log_abi:
    .asciz "[框架启动 07] 正式栈、gp 和 tp 已就绪，开始设置早期异常入口。\n"
.Lboot_log_bss:
    .asciz "[框架启动 08] 早期异常入口已就绪，S 态中断已关闭，开始清空 BSS。\n"
.Lboot_log_heap:
    .asciz "[框架启动 09] BSS 已清零，设备树地址已保存，开始初始化内核堆。\n"
.Lboot_log_main:
    .asciz "[框架启动 10] 内核堆已就绪，准备调用 oslab_main。\n"
.Lboot_log_map_failed:
    .asciz "[框架启动失败] 建立映射失败，请检查页表区大小和映射范围、权限。\n"
.Lboot_log_heap_failed:
    .asciz "[框架启动失败] 内核堆初始化失败，请核对链接脚本和堆的地址范围。\n"
.Lboot_log_returned:
    .asciz "[框架启动失败] oslab_main 意外返回，请检查入口末尾的关机或等待代码。\n"
.Lboot_log_early_trap:
    .asciz "[框架启动失败] 正式入口接管前发生异常，已保留 sepc、scause 和 stval。\n"

    .section .note.GNU-stack,"",@progbits
