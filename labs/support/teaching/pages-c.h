/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 可选的 S 态页池映射和两页读写练习。页的分配与归还由学生内核完成。
 */
#ifndef OSLAB_TEACHING_PAGES_H
#define OSLAB_TEACHING_PAGES_H
#include <stdbool.h>
#include <oslab/framework.h>
#include <oslab/memory.h>

/**
 * @brief 解码启动页表里的下一级页表地址，只供 teaching_map_pool() 查表使用。
 * @param[in] entry 上一级表的原始 64 位表项。低 10 位必须等于 1，右移 10 位取出的物理页号为 `0x83014` 至 `0x83022`，含两端。
 * @return 符合本工程启动布局时返回下级页表的内核地址，否则返回 `NULL`。返回值借自启动页表，不能自行释放。
 */
static inline volatile uint64_t *teaching_boot_table(uint64_t entry) {
    uint64_t ppn = entry >> 10;
    if ((entry & 1023) != 1 || ppn <= 0x83013 || ppn >= 0x83023) return NULL;
    return (volatile uint64_t *)((ppn << 12) + UINT64_C(0xffffffbf80000000));
}

/**
 * @brief 在启动页表的高半区补上页池映射。只允许 S 态读写，不授予执行权限。
 * 在仍使用启动根、SIE 关闭、还没复制用户根时调用一次。只用本工程的静态表。
 * @return 0 表示已装好。-16 表示调用时机不对，-17 表示已有映射，-22 表示启动表异常。
 */
static inline int32_t teaching_map_pool(void) {
    extern uint64_t __boot_page_tables_start[];
    const uint64_t offset = UINT64_C(0xffffffbf80000000);
    static uint64_t tables[80][512] __attribute__((aligned(4096)));
    uint64_t satp, status;
    __asm__ volatile("csrr %0, satp\ncsrr %1, sstatus"
                     : "=r"(satp), "=r"(status) :: "memory");
    if ((status & 2) || satp != UINT64_C(0x8000000000083013)) return -16;

    volatile uint64_t *l1 = teaching_boot_table(__boot_page_tables_start[256]);
    if (!l1) return -22;
    for (size_t i = 0; i < 80; ++i) {
        uint64_t previous = l1[48 + i];
        if (!previous) continue;
        if (i != 0) return -17;
        volatile uint64_t *old = teaching_boot_table(previous);
        if (!old) return -17;
        for (size_t j = 35; j < 512; ++j)
            if (old[j]) return -17;
        for (size_t j = 0; j < 35; ++j) tables[0][j] = old[j];
    }

    for (uint64_t n = 35; n < 80 * 512; ++n)
        tables[n / 512][n % 512] = ((UINT64_C(0x86000) + n) << 10) | 0xc7;
    __asm__ volatile("fence rw, rw" ::: "memory");
    for (size_t i = 0; i < 80; ++i) {
        uint64_t pa = (uintptr_t)tables[i] - offset;
        l1[48 + i] = ((pa >> 12) << 10) | 1;
    }
    __asm__ volatile("sfence.vma zero, zero" ::: "memory");
    return 0;
}

/**
 * @brief 试分配两张页并写入 A 和 B。归还第一页后读回第二页，最后归还第二页。
 * @param[in] teaching_page_address 地址换算函数，接收按 4096 字节对齐的页首物理地址，返回对应的内核可写指针。没有映射时返回空指针。
 * @note 结果输出到串口。未能取得两张不同的页或缺少映射时，不向页内写字节。
 * @pre 先准备页池映射和分配接口。传入有效的函数，确保返回的非空指针在归还相应页之前一直指向该页且可读写。
 */
static inline void teaching_try_pages(void *(*teaching_page_address)(uintptr_t)) {
    uint64_t a, b;
    int32_t rc = oslab_page_alloc(&a);
    if (rc != 0) {
        oslab_printf("第一页分配失败 rc=%d\n", rc);
        return;
    }
    rc = oslab_page_alloc(&b);
    if (rc != 0 || a == b) {
        if (rc != 0) oslab_printf("第二页分配失败 rc=%d\n", rc);
        else oslab_printf("两次分配得到了同一张页\n");
        (void)oslab_page_free(a);
        return;
    }

    volatile uint8_t *first = teaching_page_address(a), *second = teaching_page_address(b);
    bool mapped = first && second;
    if (mapped) {
        *first = 'A';
        *second = 'B';
        oslab_printf("两页各自读回 %c %c\n", *first, *second);
    } else {
        oslab_printf("有一张页找不到管理映射\n");
    }
    rc = oslab_page_free(a);
    // 此后只读仍归我们所有的第二张页。
    if (rc == 0 && mapped)
        oslab_printf("归还第一页后，第二页读回 %c\n", *second);
    if (rc != 0) oslab_printf("第一页归还失败 rc=%d\n", rc);
    rc = oslab_page_free(b);
    if (rc != 0) oslab_printf("第二页归还失败 rc=%d\n", rc);
}
#endif
