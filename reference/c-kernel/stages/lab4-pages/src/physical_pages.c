/** @file
 * @brief 先只分给调用者。引入用户页表后，再区分页表页和各个空间的数据页。
 */
#include "kernel.h"
#include <oslab/memory.h>

/** @brief 普通页池从这个物理地址开始，低地址的保留区不参加分配。 */
#define FIRST UINT64_C(0x86023000)
/** @brief 普通页池的物理地址上界，最后一张页从 END - PAGE_BYTES 开始。 */
#define END UINT64_C(0x90000000)
/** @brief 分配单位为 4 KiB，页首物理地址的低 12 位为零。 */
#define PAGE_BYTES 4096
/** @brief 物理区间 [FIRST, END) 能容纳的整页数，也是使用记录的长度。 */
#define PAGE_COUNT ((END - FIRST) / PAGE_BYTES)

/** @brief 每页只记是否已分配。启动时 BSS 已清零，所有页都空闲。 */
static bool used[PAGE_COUNT];
/** @brief 下次搜索的起始下标，开机时为 0。它是提示，所指的页仍可能在用。 */
static size_t next;

/**
 * @brief 利用 teaching_map_pool() 建立的 S 态专用映射访问页池。
 * @param pa 普通物理页的页首地址，按 4096 字节对齐。
 * @return 越界或未对齐返回 NULL。否则返回高半区页首指针，使用前仍须核对该页已分配。
 */
void *kernel_ptr(uintptr_t pa) {
    if (pa < FIRST || pa >= END || pa % PAGE_BYTES != 0)
        return NULL;
    /* 用物理地址加固定偏移得到高半区内核地址，始终通过这个别名清零。 */
    return (void *)(pa + UINT64_C(0xffffffbf80000000));
}

/**
 * @brief 从上一次停下的地方继续查找，分给调用者一张已清零的普通页。
 * @param physical 对齐、可写的内核变量地址，成功时接收页首物理地址。
 * @return 成功返回 0。空输出或地址转换失败返回 -22，页池耗尽返回 -12，均不改输出。
 */
int32_t oslab_page_alloc(uint64_t *physical) {
    if (physical == NULL)
        return -22;

    /* 游标可以绕回池首，每个下标至多查一次。 */
    for (size_t checked = 0; checked < PAGE_COUNT; ++checked) {
        size_t i = next;
        next = (next + 1) % PAGE_COUNT;
        if (used[i])
            continue;

        uint64_t pa = FIRST + i * PAGE_BYTES;
        void *page = kernel_ptr(pa);
        if (page == NULL)
            return -22;

        /* 这里关着中断。清零期间没有别的分配者能进来。 */
        used[i] = true;
        memset(page, 0, PAGE_BYTES);
        *physical = pa;
        return 0;
    }
    return -12;
}

/**
 * @brief 将一张已分配的页标为空闲，归还后不能再用旧地址访问。
 * @param pa 调用者持有的页首物理地址。
 * @return 成功返回 0。未对齐、越界或重复归还返回 -22，不改记录。
 */
int32_t oslab_page_free(uint64_t pa) {
    if (pa < FIRST || pa >= END || pa % PAGE_BYTES != 0)
        return -22;
    /* 先验证页首地址，再做无符号减法。重复归还不能修改使用记录。 */
    size_t i = (pa - FIRST) / PAGE_BYTES;
    if (!used[i])
        return -22;
    used[i] = false;
    return 0;
}
