/** @file
 * @brief 把内核和课程资源放进 RAM，再给每一段安排运行地址和权限。
 *
 * 想知道某个地址为什么能读或能执行，可以沿三个地方查。
 *   1. SECTIONS 把输入放进输出段，AT(...) 给出装载地址。
 *   2. PHDRS 指定每个 PT_LOAD 的读、写和执行权限。
 *   3. tools/page_table.py 读取 ELF，boot/start.S 根据生成的描述符填写页表。
 */
OUTPUT_ARCH(riscv)
/* 内核在高半区运行。OpenSBI 交出控制权时分页还没开启，所以入口写物理地址。 */
ENTRY(__kernel_entry_phys)

/* 对这里列出的高半区映射，虚拟地址减去物理地址总是这个差值。
 * 例如 _start 的运行地址是 0xffffffc000200000，装载地址是 0x80200000。 */
DIRECT_MAP_OFFSET = 0xffffffbf80000000;

/* 为内核镜像留出 [0x80200000, 0x82000000)。最后一页要让给临时栈。 */
/* 固件交出控制权时取指的物理起点，前面是固件等保留内存。 */
KERNEL_IMAGE_PHYS_START = 0x80200000;
/* 镜像预留区的物理尾后地址。镜像本身不能挤占区间末尾的临时栈。 */
KERNEL_IMAGE_PHYS_END = 0x82000000;
/* 同一批入口指令的链接地址。开启分页并完成跳转后才按这个高地址执行。 */
KERNEL_IMAGE_VMA_START = 0xffffffc000200000;
/* 镜像区的高地址上界，也用作向低地址增长的临时栈顶。 */
KERNEL_IMAGE_VMA_END = 0xffffffc002000000;
/* 临时栈只占 4096 字节。还没有正式栈时用它完成早期准备。 */
BOOT_TEMP_STACK_BYTES = 0x00001000;
/* 临时栈在高地址镜像区中的下界，由区间末端向下量出一页。 */
BOOT_TEMP_STACK_VMA = KERNEL_IMAGE_VMA_END - BOOT_TEMP_STACK_BYTES;
/* 用高地址下界减去映射偏移，得到分页前可用的物理下界。 */
BOOT_TEMP_STACK_PHYS = BOOT_TEMP_STACK_VMA - DIRECT_MAP_OFFSET;
/* 入口符号换算量。把链接地址减去它，才能写入 ELF 里给固件使用的入口。 */
BOOT_ENTRY_VMA_TO_PHYS = DIRECT_MAP_OFFSET;

/* 跳到高半区后换用 64 KiB 的正式栈。栈的低地址端和前面的镜像之间空出一页。 */
/* 正式内核栈占用的第一字节。下方的保护页留空以便发现越界。 */
KERNEL_STACK_PHYS_START = 0x82001000;
/* 栈容量按字节计。准备 sp 时取起点加容量，并保持 16 字节对齐。 */
KERNEL_STACK_BYTES = 0x00010000;
/* 高地址栈的低端，不能直接用作向下增长的初始 sp。 */
KERNEL_STACK_VMA_START = 0xffffffc002001000;

/* 正式栈之后再空出一页。这里的 16 MiB 固定堆在进入 oslab_main 前就能用了。 */
/* 固定堆的物理下界，与栈上界相隔一页。 */
KERNEL_HEAP_PHYS_START = 0x82012000;
/* 堆的字节容量，按 16 MiB 保留。这些页面不会再进入普通页分配器。 */
KERNEL_HEAP_BYTES = 0x01000000;
/* 堆管理器使用的高地址起点，分配结果是内核指针。 */
KERNEL_HEAP_VMA_START = 0xffffffc002012000;

/* 启动页表区共 64 KiB。第一张是根表，其余的表由启动代码按需分配。 */
/* 第一张根表的物理起点。写 satp 时取其物理页号。 */
BOOT_TABLES_PHYS_START = 0x83013000;
/* 按字节保留 16 张 4 KiB 表，包含根表本身。 */
BOOT_TABLES_BYTES = 0x00010000;
/* 高地址代码通过这里读启动表，查看表项不必切回分页前的环境。 */
BOOT_TABLES_VMA_START = 0xffffffc003013000;

/* 分别给 ramdisk、测试代码和测试输入留 36、4、8 MiB。
 * 每段内容实际占多少字节，等到链接完才知道。 */
/* 初始镜像在内存中的装载位置，内核启动后的修改也留在内存中。 */
RAMDISK_PHYS_START = 0x83023000;
/* 可容纳的最大字节数。挂载时只统计到 __ramdisk_used_end 为止。 */
RAMDISK_BYTES = 0x02400000;
/* 内核以这个虚拟地址作为镜像开头。文件项里的偏移从这里量起。 */
RAMDISK_VMA_START = 0xffffffc003023000;
/* 公开测试代码和数据在物理内存里的预留起点。 */
TESTCASE_API_PHYS_START = 0x85423000;
/* 公开测试区域的字节上限，避免链接时覆盖后面的用户程序输入。 */
TESTCASE_API_BYTES = 0x00400000;
/* 内核调用测试入口时使用的高地址区域起点。 */
TESTCASE_API_VMA_START = 0xffffffc005423000;
/* 内嵌用户程序资源的物理起点，和内存盘分开存放。 */
TESTCASE_ELF_PHYS_START = 0x85823000;
/* 内嵌测试输入的字节容量。末端也是普通页池的物理起点。 */
TESTCASE_ELF_BYTES = 0x00800000;
/* 内核读取测试输入的虚拟起点。真正运行用户程序前还要装入它自己的地址空间。 */
TESTCASE_ELF_VMA_START = 0xffffffc005823000;

/* ELF 的权限位从低到高是 X、W、R。5 为读和执行，4 为只读，6 为读写。
 * 启动工具再把它们换算成 Sv39 页表项里的权限位。 */
PHDRS
{
  kernel_text PT_LOAD FLAGS(5);
  boot_temp_stack PT_LOAD FLAGS(6);
  kernel_rodata PT_LOAD FLAGS(4);
  kernel_data PT_LOAD FLAGS(6);
  kernel_stack PT_LOAD FLAGS(6);
  kernel_heap PT_LOAD FLAGS(6);
  boot_page_tables PT_LOAD FLAGS(6);
  ramdisk PT_LOAD FLAGS(6);
  testcase_api PT_LOAD FLAGS(5);
  testcase_elf PT_LOAD FLAGS(4);
}

SECTIONS
{
  . = KERNEL_IMAGE_VMA_START;
  __kernel_image_start = KERNEL_IMAGE_VMA_START;
  __kernel_image_phys_start = KERNEL_IMAGE_PHYS_START;

  /* 把入口放在最前面。固件直接跳到这里，链接器找不到普通调用者，
   * 需要 KEEP 防止入口被当成无用代码删除。 */
  .text : AT(ADDR(.text) - DIRECT_MAP_OFFSET)
  {
    KEEP(*(.text.entry))
    *(.text .text.*)
  } :kernel_text

  . = ALIGN(0x1000);
  /* 只读数据另起一页。即便没有输入，BYTE(0) 也会为它保留一个字节。 */
  .rodata : AT(ADDR(.rodata) - DIRECT_MAP_OFFSET)
  {
    *(.rodata .rodata.*)
    BYTE(0)
  } :kernel_rodata

  . = ALIGN(0x1000);
  /* 可写数据。gp 放在小数据区附近。 */
  .data : AT(ADDR(.data) - DIRECT_MAP_OFFSET)
  {
    *(.data .data.*)
    /* 加 0x800 后，以 gp 为基准的 12 位有符号偏移可以向前覆盖到这里。 */
    __global_pointer$ = . + 0x800;
    *(.sdata .sdata.*)
  } :kernel_data

  . = ALIGN(0x1000);
  /* NOLOAD 只留内存，不在文件里存放一大段零。
   * 启动时只清空 [__bss_start, __bss_end)，已经建立的页表和课程资源都在外面。 */
  .bss (NOLOAD) : AT(ADDR(.bss) - DIRECT_MAP_OFFSET)
  {
    __bss_start = .;
    *(.bss .bss.*)
    *(.sbss .sbss.*)
    *(COMMON)
    /* 即使没有全局变量，这个区间也至少有一个字节。 */
    . += 1;
    __bss_end = .;
  } :kernel_data
  /* 镜像到这里就写完了，后面还要给临时栈留出空间。 */
  __kernel_image_used_end = .;

  /* 临时栈占预留区的最后一页，分页前用它的物理地址。 */
  . = BOOT_TEMP_STACK_VMA;
  .boot_temp_stack (NOLOAD) : AT(BOOT_TEMP_STACK_PHYS)
  {
    __boot_temp_stack_start = .;
    . += BOOT_TEMP_STACK_BYTES;
    __boot_temp_stack_end = .;
    __boot_temp_stack_top = .;
  } :boot_temp_stack
  __boot_temp_stack_phys_start = BOOT_TEMP_STACK_PHYS;
  __boot_temp_stack_phys_end = BOOT_TEMP_STACK_PHYS + BOOT_TEMP_STACK_BYTES;
  __kernel_entry_phys = KERNEL_IMAGE_PHYS_START;
  /* 优先用汇编定义的标号。分页前下断点时，取它的物理地址。 */
  PROVIDE(__boot_entry_stack_ready = _start);
  __boot_entry_stack_ready_phys = __boot_entry_stack_ready - BOOT_ENTRY_VMA_TO_PHYS;
  ASSERT(__kernel_image_used_end <= __boot_temp_stack_start, "kernel image payload overlaps physical-entry temporary stack")
  ASSERT(__boot_temp_stack_end == KERNEL_IMAGE_VMA_END, "temporary stack must end at kernel image reservation boundary")

  __kernel_image_end = KERNEL_IMAGE_VMA_END;
  __kernel_image_phys_end = KERNEL_IMAGE_PHYS_END;

  /* 各个 end 都是右边界。栈从 __kernel_stack_top 向低地址增长。 */
  __kernel_stack_start = KERNEL_STACK_VMA_START;
  __kernel_stack_phys_start = KERNEL_STACK_PHYS_START;
  . = KERNEL_STACK_VMA_START;
  .kernel_stack (NOLOAD) : AT(KERNEL_STACK_PHYS_START)
  {
    . += KERNEL_STACK_BYTES;
  } :kernel_stack
  __kernel_stack_end = .;
  __kernel_stack_top = .;
  __kernel_stack_phys_end = KERNEL_STACK_PHYS_START + KERNEL_STACK_BYTES;

  __kernel_heap_start = KERNEL_HEAP_VMA_START;
  __kernel_heap_phys_start = KERNEL_HEAP_PHYS_START;
  . = KERNEL_HEAP_VMA_START;
  .kernel_heap (NOLOAD) : AT(KERNEL_HEAP_PHYS_START)
  {
    . += KERNEL_HEAP_BYTES;
  } :kernel_heap
  /* usable_end 限定分配器可以使用的范围，reserved_end 标出保留区末尾。
   * 这次启动映射了整块内核堆，两者相同。 */
  __kernel_heap_usable_end = .;
  __kernel_heap_reserved_end = .;
  __kernel_heap_phys_reserved_end = KERNEL_HEAP_PHYS_START + KERNEL_HEAP_BYTES;

  __boot_page_tables_start = BOOT_TABLES_VMA_START;
  __boot_page_tables_phys_start = BOOT_TABLES_PHYS_START;
  . = BOOT_TABLES_VMA_START;
  .boot_page_tables : AT(BOOT_TABLES_PHYS_START)
  {
    KEEP(*(.boot_page_tables .boot_page_tables.*))
  } :boot_page_tables
  /* 汇编给根表留了一页，__boot_page_tables_end 则覆盖预留的全部 64 KiB。
   * 下面的 NOLOAD 小段让相应的 PT_LOAD 保留下来，又不用把整个保留区写进文件。 */
  __boot_page_tables_used_end = .;
  .boot_page_tables_anchor (NOLOAD) : AT(ADDR(.boot_page_tables_anchor) - DIRECT_MAP_OFFSET)
  {
    . += 1;
  } :boot_page_tables
  __boot_page_tables_end = BOOT_TABLES_VMA_START + BOOT_TABLES_BYTES;
  __boot_page_tables_phys_end = BOOT_TABLES_PHYS_START + BOOT_TABLES_BYTES;

  /* 启动时随 ELF 一起装入可写的 MiniFS 镜像。挂载时请用
   * [__ramdisk_start, __ramdisk_used_end)。__ramdisk_end 只表示预留区的上界。 */
  __ramdisk_start = RAMDISK_VMA_START;
  __ramdisk_phys_start = RAMDISK_PHYS_START;
  . = RAMDISK_VMA_START;
  .ramdisk : AT(RAMDISK_PHYS_START)
  {
    KEEP(*(.ramdisk .ramdisk.*))
  } :ramdisk
  __ramdisk_used_end = .;
  .ramdisk_anchor (NOLOAD) : AT(ADDR(.ramdisk_anchor) - DIRECT_MAP_OFFSET)
  {
    . += 1;
  } :ramdisk
  __ramdisk_end = RAMDISK_VMA_START + RAMDISK_BYTES;
  __ramdisk_phys_end = RAMDISK_PHYS_START + RAMDISK_BYTES;
  ramdisk_start = __ramdisk_start;
  ramdisk_end = __ramdisk_end;

  /* 测试函数在可执行段。它们要修改的变量仍放在普通 .data 或 .bss 里。 */
  __testcase_api_start = TESTCASE_API_VMA_START;
  __testcase_api_phys_start = TESTCASE_API_PHYS_START;
  . = TESTCASE_API_VMA_START;
  .testcase_api : AT(TESTCASE_API_PHYS_START)
  {
    KEEP(*(.testcase_api .testcase_api.*))
  } :testcase_api
  __testcase_api_used_end = .;
  .testcase_api_anchor (NOLOAD) : AT(ADDR(.testcase_api_anchor) - DIRECT_MAP_OFFSET)
  {
    . += 1;
  } :testcase_api
  __testcase_api_end = TESTCASE_API_VMA_START + TESTCASE_API_BYTES;
  __testcase_api_phys_end = TESTCASE_API_PHYS_START + TESTCASE_API_BYTES;
  testcase_api_start = __testcase_api_start;
  testcase_api_end = __testcase_api_end;

  /* 测试输入目录只读。__course_inputs_start 到 __course_inputs_end
   * 是按名称取文件时可以访问的区间，末尾未使用的空间不在里面。 */
  __testcase_elf_start = TESTCASE_ELF_VMA_START;
  __testcase_elf_phys_start = TESTCASE_ELF_PHYS_START;
  . = TESTCASE_ELF_VMA_START;
  .testcase_elf : AT(TESTCASE_ELF_PHYS_START)
  {
    __course_inputs_start = .;
    KEEP(*(.testcase_elf .testcase_elf.*))
    __course_inputs_end = .;
  } :testcase_elf
  __testcase_elf_used_end = .;
  .testcase_elf_anchor (NOLOAD) : AT(ADDR(.testcase_elf_anchor) - DIRECT_MAP_OFFSET)
  {
    . += 1;
  } :testcase_elf
  __testcase_elf_end = TESTCASE_ELF_VMA_START + TESTCASE_ELF_BYTES;
  __testcase_elf_phys_end = TESTCASE_ELF_PHYS_START + TESTCASE_ELF_BYTES;
  testcase_elf_start = __testcase_elf_start;
  testcase_elf_end = __testcase_elf_end;

  /* 链接时核对各区容量。构建工具还会比较前后两次链接得到的映射。 */
  ASSERT(__kernel_image_used_end <= KERNEL_IMAGE_VMA_END, "kernel image exceeds kernel reservation")
  ASSERT(SIZEOF(.kernel_stack) == KERNEL_STACK_BYTES, "kernel stack reservation size drift")
  ASSERT(SIZEOF(.kernel_heap) == KERNEL_HEAP_BYTES, "kernel heap reservation size drift")
  ASSERT(SIZEOF(.boot_page_tables) <= BOOT_TABLES_BYTES, "boot page tables exceed kernel reservation")
  ASSERT(SIZEOF(.ramdisk) <= RAMDISK_BYTES, "ramdisk exceeds reserved resource slot")
  ASSERT(SIZEOF(.testcase_api) <= TESTCASE_API_BYTES, "test API exceeds reserved resource slot")
  ASSERT(SIZEOF(.testcase_elf) <= TESTCASE_ELF_BYTES, "test ELF exceeds reserved resource slot")
}
