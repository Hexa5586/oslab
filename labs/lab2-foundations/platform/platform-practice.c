#include "platform-practice.h"
#include "../../support/judge/protocol.h"

/* 这里只比较地址。即便地址落在设备区，也不会去读那个地址。 */
#define PAGE UINT64_C(4096)
#define RAM_START UINT64_C(0x80000000)
#define RAM_END OSLAB_JUDGE_RAM_END
#define FREE_START OSLAB_JUDGE_POOL_START
/* 链接脚本用绝对符号给出物理边界。高地址内核用 PC 相对寻址够不到
 * 这些低地址，所以把符号值存在数组里。volatile 让编译器保留这次读。 */
extern const char __kernel_image_phys_start[], __kernel_image_phys_end[];
extern const char __kernel_stack_phys_start[], __kernel_stack_phys_end[];
extern const char __kernel_heap_phys_start[], __kernel_heap_phys_reserved_end[];
extern const char __boot_page_tables_phys_start[], __boot_page_tables_phys_end[];
extern const char __ramdisk_phys_start[], __ramdisk_phys_end[];
extern const char __testcase_api_phys_start[], __testcase_api_phys_end[];
extern const char __testcase_elf_phys_start[], __testcase_elf_phys_end[];
static const volatile uintptr_t linked_bounds[14] = {
    (uintptr_t)__kernel_image_phys_start,     (uintptr_t)__kernel_image_phys_end,
    (uintptr_t)__kernel_stack_phys_start,     (uintptr_t)__kernel_stack_phys_end,
    (uintptr_t)__kernel_heap_phys_start,      (uintptr_t)__kernel_heap_phys_reserved_end,
    (uintptr_t)__boot_page_tables_phys_start, (uintptr_t)__boot_page_tables_phys_end,
    (uintptr_t)__ramdisk_phys_start,          (uintptr_t)__ramdisk_phys_end,
    (uintptr_t)__testcase_api_phys_start,     (uintptr_t)__testcase_api_phys_end,
    (uintptr_t)__testcase_elf_phys_start,     (uintptr_t)__testcase_elf_phys_end};

static void constants(const char *variant, const struct oslab_platform_snapshot *actual) {
    static const char *const ids[13] = {"ram.start",  "ram.bytes",   "ram.end",  "uart.base",
                                        "uart.bytes", "uart.clock",  "uart.irq", "rtc.base",
                                        "rtc.bytes",  "timebase.hz", "rtc.date", "rtc.clock",
                                        "rtc.drift"};
    oslab_judge_case_begin(2, "platform", "platform.constants", 0, variant, "main");
    for (unsigned i = 0; i < 10; ++i)
        oslab_judge_check_u64(ids[i], oslab_judge_label(ids[i]), oslab_judge_expected(ids[i]),
                              actual->values[i]);
    for (unsigned i = 0; i < 3; ++i)
        oslab_judge_check_text(ids[10 + i], oslab_judge_label(ids[10 + i]), 0, actual->strings[i]);
    oslab_judge_case_end();
}

void oslab_judge_lab_2_case_platform_constants_testcase(void) {
    struct oslab_platform_snapshot actual = {0};
    oslab_judge_text("[实验二] 对照 C 和 Rust 的平台定义，检查十个数值和三个字符串。\n");
    oslab_platform_practice_c_snapshot(&actual);
    constants("c", &actual);
    oslab_platform_practice_rust_snapshot(&actual);
    constants("rust", &actual);
}

/* 先判断页对齐，再判断完整[pa,pa+4096)；减法比较避免末端加法溢出。
 * 0=RAM外，1=保留，2=可分配，3=未对齐。这里不解引用物理地址。 */
static uint64_t classify(uint64_t pa) {
    if (pa % PAGE)
        return 3;
    if (pa < RAM_START || pa > RAM_END - PAGE)
        return 0;
    return pa < FREE_START ? 1 : 2;
}

void oslab_judge_lab_2_case_platform_boundaries_testcase(void) {
    static const uint64_t addresses[7] = {
        0x80000000, 0x7ffff000, OSLAB_JUDGE_RAM_END, 0x86022000, OSLAB_JUDGE_POOL_START,
        0x8ffff000, 0x86023001};
    static const char *const ids[7] = {"page.firmware",      "page.before_ram", "page.ram_end",
                                       "page.last_reserved", "page.first_free", "page.last_free",
                                       "page.unaligned"};
    oslab_judge_case_begin(2, "platform", "platform.boundaries", 0, "default", "main");
    oslab_judge_text("[实验二] 只按地址分类。0 在 RAM 外，1 已保留，2 可分配，3 未对齐。\n");
    for (unsigned i = 0; i < 7; ++i)
        oslab_judge_check_u64(ids[i], oslab_judge_label(ids[i]), oslab_judge_expected(ids[i]),
                              classify(addresses[i]));
    oslab_judge_case_end();
}

void oslab_judge_lab_2_case_platform_reservations_testcase(void) {
    static const char *const ids[14] = {
        "image.start", "image.end",    "stack.start", "stack.end",     "heap.start",
        "heap.end",    "tables.start", "tables.end",  "ramdisk.start", "ramdisk.end",
        "api.start",   "api.end",      "elf.start",   "elf.end"};
    oslab_judge_case_begin(2, "platform", "platform.reservations", 0, "default", "main");
    oslab_judge_text("[实验二] 核对链接脚本预留的范围。资源只装了一小段，整段仍要保留。\n");
    uint64_t b[14];
    for (unsigned i = 0; i < 14; ++i) {
        b[i] = linked_bounds[i];
        oslab_judge_check_u64(ids[i], oslab_judge_label(ids[i]), oslab_judge_expected(ids[i]),
                              b[i]);
    }
    /* 固件、映像、三个guard、栈、堆、页表、ramdisk、API、ELF共十一段。
     * 端点来自实际链接值；反向或RAM外区间不参与页数减法。 */
    const uint64_t regions[11][2] = {{RAM_START, b[0]}, {b[0], b[1]},   {b[1], b[2]},  {b[2], b[3]},
                                     {b[3], b[4]},      {b[4], b[5]},   {b[5], b[6]},  {b[6], b[7]},
                                     {b[8], b[9]},      {b[10], b[11]}, {b[12], b[13]}};
    uint64_t aligned = 1, contiguous = 1, nonoverlap = 1, reserved = 0, previous = RAM_START;
    for (unsigned i = 0; i < 11; ++i) {
        uint64_t start = regions[i][0], end = regions[i][1];
        if (start % PAGE || end % PAGE)
            aligned = 0;
        if (start != previous)
            contiguous = 0;
        if (start < previous || end <= start || end > RAM_END)
            nonoverlap = 0;
        if (end > start && start >= RAM_START && end <= RAM_END)
            reserved += (end - start) / PAGE;
        previous = end;
    }
    if (previous != FREE_START)
        contiguous = 0;
    oslab_judge_check_u64("regions.aligned", oslab_judge_label("regions.aligned"),
                          oslab_judge_expected("regions.aligned"), aligned);
    oslab_judge_check_u64("regions.contiguous", oslab_judge_label("regions.contiguous"),
                          oslab_judge_expected("regions.contiguous"), contiguous);
    oslab_judge_check_u64("regions.nonoverlap", oslab_judge_label("regions.nonoverlap"),
                          oslab_judge_expected("regions.nonoverlap"), nonoverlap);
    oslab_judge_check_u64("pages.total", oslab_judge_label("pages.total"),
                          oslab_judge_expected("pages.total"), (RAM_END - RAM_START) / PAGE);
    oslab_judge_check_u64("pages.reserved", oslab_judge_label("pages.reserved"),
                          oslab_judge_expected("pages.reserved"), reserved);
    oslab_judge_check_u64("pages.free", oslab_judge_label("pages.free"),
                          oslab_judge_expected("pages.free"),
                          b[13] >= RAM_START && b[13] <= RAM_END ? (RAM_END - b[13]) / PAGE : 0);
    oslab_judge_case_end();
}

void oslab_judge_lab_2_group_platform_testcase(void) {
    oslab_judge_lab_2_case_platform_constants_testcase();
    oslab_judge_lab_2_case_platform_boundaries_testcase();
    oslab_judge_lab_2_case_platform_reservations_testcase();
}
