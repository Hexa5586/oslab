/* 每项练习都可以单独调用。分配过的堆对象在该项返回前释放。 */
#include "practice.h"
#include "../../support/judge/protocol.h"
#include <oslab/framework.h>
extern const unsigned char __ramdisk_start[], __ramdisk_used_end[], __ramdisk_end[];
extern const unsigned char __testcase_api_start[], __testcase_api_used_end[], __testcase_api_end[];
extern const unsigned char __testcase_elf_start[], __testcase_elf_used_end[], __testcase_elf_end[];
extern const unsigned char __kernel_heap_start[], __kernel_heap_usable_end[];
#define MIB ((size_t)1048576)
#define EXPECT(id, label, value) ((void)oslab_judge_check_u64(id, label, 1, (uint64_t)!!(value)))
static void begin(const char *id, const char *name, const char *step) {
    oslab_judge_case_begin(2, "practice", id, name, "default", "main");
    oslab_judge_text("[实验二] ");
    oslab_judge_text(step);
    oslab_judge_text("\n");
}
static bool contains(uintptr_t start, uintptr_t end, size_t offset, size_t count) {
    /* 先确认 offset 在区间内，再减去它。直接算 offset + count 可能溢出。 */
    return end >= start && offset <= end - start && count <= end - start - offset;
}
static bool span(const void *p, size_t size, size_t alignment) {
    uintptr_t a = (uintptr_t)p, start = (uintptr_t)__kernel_heap_start;
    uintptr_t end = (uintptr_t)__kernel_heap_usable_end;
    return p && a >= start && a % alignment == 0 && contains(start, end, a - start, size);
}
static bool disjoint(const void *a, size_t an, const void *b, size_t bn) {
    /* span 已检查过加法。这里比较两个半开区间。 */
    return (uintptr_t)a + an <= (uintptr_t)b || (uintptr_t)b + bn <= (uintptr_t)a;
}
static void fill(unsigned char *p, size_t n, unsigned char value) {
    /* 用 volatile 让编译器保留每次读写。 */
    for (size_t i = 0; i < n; ++i)
        ((volatile unsigned char *)p)[i] = value;
}
static bool check(const unsigned char *p, size_t n, unsigned char value) {
    for (size_t i = 0; i < n; ++i)
        if (((const volatile unsigned char *)p)[i] != value)
            return false;
    return true;
}

static unsigned callback_count;
static uint64_t callback(uint64_t value) {
    ++callback_count;
    return value * UINT64_C(3);
}
void oslab_judge_lab_2_case_interfaces_direct_testcase(void) {
    begin("interfaces.direct", 0, "给外部函数传入 7，预期返回 12。");
    oslab_judge_check_u64("direct.result", oslab_judge_label("direct.result"),
                          oslab_judge_expected("direct.result"), oslab_linking_external_add(7));
    oslab_judge_case_end();
}
void oslab_judge_lab_2_case_interfaces_callback_testcase(void) {
    begin("interfaces.callback", 0, "这次仍传入 7。预期回调一次，最后得到 26。");
    callback_count = 0;
    oslab_judge_check_u64("callback.result", oslab_judge_label("callback.result"),
                          oslab_judge_expected("callback.result"),
                          oslab_linking_external_callback(7, callback));
    oslab_judge_check_u64("callback.count", oslab_judge_label("callback.count"),
                          oslab_judge_expected("callback.count"), callback_count);
    oslab_judge_case_end();
}
void oslab_judge_lab_2_case_interfaces_resource_boundaries_testcase(void) {
    begin("interfaces.resource-boundaries", 0,
          "从链接符号读出资源范围，试读末尾，再试一个会溢出的长度。");
    uintptr_t rs = (uintptr_t)__ramdisk_start, ru = (uintptr_t)__ramdisk_used_end,
              re = (uintptr_t)__ramdisk_end;
    uintptr_t as = (uintptr_t)__testcase_api_start, au = (uintptr_t)__testcase_api_used_end,
              ae = (uintptr_t)__testcase_api_end;
    uintptr_t es = (uintptr_t)__testcase_elf_start, eu = (uintptr_t)__testcase_elf_used_end,
              ee = (uintptr_t)__testcase_elf_end;
    oslab_judge_fact("ramdisk_start", rs);
    oslab_judge_fact("ramdisk_used_end", ru);
    oslab_judge_fact("ramdisk_end", re);
    oslab_judge_fact("api_start", as);
    oslab_judge_fact("api_used_end", au);
    oslab_judge_fact("api_end", ae);
    oslab_judge_fact("elf_start", es);
    oslab_judge_fact("elf_used_end", eu);
    oslab_judge_fact("elf_end", ee);
    EXPECT("resource.ramdisk", "ramdisk边界有序且第8偏移有效",
           rs <= ru && ru <= re && contains(rs, ru, 8, 1));
    oslab_judge_check_u64("resource.byte", oslab_judge_label("resource.byte"),
                          oslab_judge_expected("resource.byte"),
                          contains(rs, ru, 8, 1) ? __ramdisk_start[8] : 0);
    size_t n = ru >= rs ? ru - rs : 0;
    EXPECT("resource.end-byte", "有效载荷尾端不能读一字节", !contains(rs, ru, n, 1));
    EXPECT("resource.end-empty", "有效载荷尾端允许空切片", contains(rs, ru, n, 0));
    EXPECT("resource.overflow", "超大偏移必须拒绝", !contains(rs, ru, SIZE_MAX, 1));
    EXPECT("resource.api", "API对象区边界有序", as <= au && au <= ae);
    EXPECT("resource.elf", "用户ELF区边界有序", es <= eu && eu <= ee);
    EXPECT("resource.external", "外部函数位于实际API对象区",
           (uintptr_t)oslab_linking_external_add >= as &&
               contains(as, au, (uintptr_t)oslab_linking_external_add - as, 1));
    oslab_judge_case_end();
}

/* 把指针放在栈上，这样堆用尽时也能检查和释放每个对象。 */
static const size_t sizes[3] = {97, 193, 4097}, alignments[3] = {0, 64, 4096};
struct Objects {
    unsigned char *small[3], *large[16];
    unsigned count;
    bool valid, exhausted;
};
static bool small_ok(const struct Objects *o) {
    bool ok = true;
    for (unsigned i = 0; i < 3; ++i) {
        bool fits = span(o->small[i], sizes[i], alignments[i] ? alignments[i] : 16);
        ok = ok && fits;
        if (fits)
            ok = check(o->small[i], sizes[i], (unsigned char)(0xa1 + i)) && ok;
        for (unsigned j = 0; j < i; ++j)
            if (o->small[i] && o->small[j])
                ok = disjoint(o->small[i], sizes[i], o->small[j], sizes[j]) && ok;
    }
    return ok;
}
static struct Objects prepare(void) {
    struct Objects o = {0};
    o.valid = true;
    for (unsigned i = 0; i < 3; ++i) {
        o.small[i] = oslab_heap_alloc(sizes[i], alignments[i]);
        bool fits = span(o.small[i], sizes[i], alignments[i] ? alignments[i] : 16);
        oslab_judge_fact("allocation_size", sizes[i]);
        oslab_judge_fact("allocation_address", (uintptr_t)o.small[i]);
        o.valid = fits && o.valid;
        if (fits)
            fill(o.small[i], sizes[i], (unsigned char)(0xa1 + i));
    }
    o.valid = small_ok(&o) && o.valid;
    return o;
}
static bool live_ok(const struct Objects *o) {
    bool ok = small_ok(o);
    for (unsigned i = 0; i < o->count; ++i) {
        bool fits = span(o->large[i], MIB, 4096);
        ok = fits && ok;
        if (fits)
            ok = check(o->large[i], MIB, (unsigned char)(i + 1)) && ok;
        for (unsigned j = 0; j < i; ++j)
            ok = disjoint(o->large[i], MIB, o->large[j], MIB) && ok;
        for (unsigned j = 0; j < 3; ++j)
            if (o->small[j])
                ok = disjoint(o->large[i], MIB, o->small[j], sizes[j]) && ok;
    }
    return ok;
}
static void pressure(struct Objects *o) {
    oslab_judge_text("[实验二] 每次申请并写满 1 MiB，最多 16 块。\n");
    while (o->count < 16) {
        unsigned char *q = oslab_heap_alloc(MIB, 4096);
        if (!q) {
            o->exhausted = true;
            break;
        }
        unsigned i = o->count++;
        o->large[i] = q;
        bool fits = span(q, MIB, 4096);
        o->valid = fits && o->valid;
        if (fits)
            fill(q, MIB, (unsigned char)(i + 1));
    }
    oslab_judge_fact("pressure_live_blocks", o->count);
    void *again = oslab_heap_alloc(MIB, 4096);
    o->exhausted = o->exhausted && !again;
    if (again)
        oslab_heap_free(again);
    o->valid = live_ok(o) && o->valid;
}
static void release(struct Objects *o) {
    for (unsigned i = 0; i < o->count; ++i)
        oslab_heap_free(o->large[i]);
    for (unsigned i = 0; i < 3; ++i)
        oslab_heap_free(o->small[i]);
}
void oslab_judge_lab_2_case_heap_allocate_read_testcase(void) {
    begin("heap.allocate-read", 0,
          "分配 97、193 和 4097 字节，分别检查默认、64 字节和整页对齐，再逐字节读回。");
    oslab_judge_check_u64("heap.capacity", oslab_judge_label("heap.capacity"),
                          oslab_judge_expected("heap.capacity"), oslab_heap_usable_bytes());
    struct Objects o = prepare();
    EXPECT("heap.objects", "合法范围、对齐、互不重叠及完整内容", o.valid);
    release(&o);
    oslab_judge_case_end();
}
void oslab_judge_lab_2_case_heap_invalid_preserve_testcase(void) {
    begin("heap.invalid-preserve", 0, "保留三个对象，检查错误的大小和对齐值会不会破坏已有内容。");
    struct Objects o = prepare();
    EXPECT("heap.prepare", "存活对象准备成功", o.valid);
    const size_t bad_size[5] = {0, 16, 16, 16, SIZE_MAX}, bad_align[5] = {16, 8, 24, 8192, 16};
    const char *ids[5] = {"invalid.zero", "invalid.align8", "invalid.align24", "invalid.align8192",
                          "invalid.overflow"};
    for (unsigned i = 0; i < 5; ++i) {
        void *bad = oslab_heap_alloc(bad_size[i], bad_align[i]);
        oslab_judge_fact("invalid_size", bad_size[i]);
        oslab_judge_fact("invalid_alignment", bad_align[i]);
        oslab_judge_check_u64(ids[i], "非法请求返回空指针", 0, (uintptr_t)bad);
        if (bad)
            oslab_heap_free(bad);
    }
    oslab_heap_free(NULL);
    EXPECT("heap.preserved", "非法请求与free(NULL)后存活对象完整", small_ok(&o));
    release(&o);
    oslab_judge_case_end();
}
void oslab_judge_lab_2_case_heap_exhaust_preserve_testcase(void) {
    begin("heap.exhaust-preserve", 0, "先留几个小对象，把堆用完后再检查每个对象的内容。");
    struct Objects o = prepare();
    EXPECT("heap.prepare", "存活对象准备成功", o.valid);
    pressure(&o);
    EXPECT("heap.exhausted", "真实申请失败且再次申请仍失败", o.exhausted && o.count > 0);
    EXPECT("heap.preserved", "耗尽后全部对象无重叠且内容完整", o.valid);
    release(&o);
    oslab_judge_case_end();
}
void oslab_judge_lab_2_case_heap_release_reuse_testcase(void) {
    begin("heap.release-reuse", 0,
          "堆用完后先归还一块，试着重新申请。最后全部释放，再按原大小逐个申请。");
    struct Objects o = prepare();
    pressure(&o);
    unsigned count = o.count;
    EXPECT("heap.prepare", "真实耗尽且所有对象完整", o.valid && o.exhausted && count > 0);
    bool reused = false;
    if (count) {
        oslab_heap_free(o.large[0]);
        o.large[0] = oslab_heap_alloc(MIB, 4096);
        reused = span(o.large[0], MIB, 4096);
        if (reused)
            fill(o.large[0], MIB, 1);
        reused = live_ok(&o) && reused;
    }
    EXPECT("heap.single-reuse", "释放一块后重新分配且其余对象保持", reused);
    release(&o);
    struct Objects retry = prepare();
    bool ok = retry.valid;
    for (unsigned i = 0; i < count; ++i) {
        unsigned char *q = oslab_heap_alloc(MIB, 4096);
        retry.large[retry.count++] = q;
        bool fits = span(q, MIB, 4096);
        ok = fits && ok;
        if (fits)
            fill(q, MIB, (unsigned char)(i + 1));
    }
    EXPECT("heap.full-reuse", "原尺寸集合全部可再分配、无重叠且内容完整", live_ok(&retry) && ok);
    release(&retry);
    oslab_judge_check_u64("heap.capacity", oslab_judge_label("heap.capacity"),
                          oslab_judge_expected("heap.capacity"), oslab_heap_usable_bytes());
    oslab_judge_case_end();
}
static uintptr_t status(void) {
    uintptr_t v;
    __asm__ volatile("csrr %0,sstatus" : "=r"(v));
    return v;
}
static bool sie_is(unsigned value) { return ((status() >> 1) & 1) == value; }
static bool sie_checks(unsigned value) {
    if (value)
        __asm__ volatile("csrsi sstatus,2" ::: "memory");
    else
        __asm__ volatile("csrci sstatus,2" ::: "memory");
    size_t capacity = oslab_heap_usable_bytes();
    bool ok = sie_is(value) && capacity == 16 * MIB;
    oslab_judge_fact("sie_after_capacity", status() & 2);
    void *p = oslab_heap_alloc(33, 16);
    ok = (p && sie_is(value)) && ok;
    oslab_judge_fact("sie_after_allocate", status() & 2);
    void *invalid = oslab_heap_alloc(SIZE_MAX, 16);
    ok = (!invalid && sie_is(value)) && ok;
    oslab_judge_fact("sie_after_invalid", status() & 2);
    if (invalid)
        oslab_heap_free(invalid);
    oslab_heap_free(p);
    ok = sie_is(value) && ok;
    oslab_judge_fact("sie_after_free", status() & 2);
    oslab_heap_free(NULL);
    oslab_judge_fact("sie_after_free_null", status() & 2);
    return sie_is(value) && ok;
}
void oslab_judge_lab_2_case_heap_restore_sie_testcase(void) {
    begin("heap.restore-sie", 0, "先屏蔽各中断源。分别把 SIE 置 0 和 1，检查分配成败是否改变它。");
    uintptr_t saved = status(), saved_sie, masked;
    __asm__ volatile("csrrw %0,sie,zero" : "=r"(saved_sie)::"memory");
    __asm__ volatile("csrr %0,sie" : "=r"(masked));
    bool zero = sie_checks(0), one = sie_checks(1);
    __asm__ volatile("csrci sstatus,2" ::: "memory");
    __asm__ volatile("csrw sie,%0" ::"r"(saved_sie) : "memory");
    if (saved & 2)
        __asm__ volatile("csrsi sstatus,2" ::: "memory");
    oslab_judge_check_u64("sie.masked", oslab_judge_label("sie.masked"),
                          oslab_judge_expected("sie.masked"), masked);
    EXPECT("sie.zero", "所有堆调用保持SIE=0", zero);
    EXPECT("sie.one", "所有堆调用保持SIE=1", one);
    oslab_judge_case_end();
}
void oslab_judge_lab_2_group_practice_testcase(void) {
    oslab_judge_lab_2_case_interfaces_direct_testcase();
    oslab_judge_lab_2_case_interfaces_callback_testcase();
    oslab_judge_lab_2_case_interfaces_resource_boundaries_testcase();
    oslab_judge_lab_2_case_heap_allocate_read_testcase();
    oslab_judge_lab_2_case_heap_invalid_preserve_testcase();
    oslab_judge_lab_2_case_heap_exhaust_preserve_testcase();
    oslab_judge_lab_2_case_heap_release_reuse_testcase();
    oslab_judge_lab_2_case_heap_restore_sie_testcase();
}
