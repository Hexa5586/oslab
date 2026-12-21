/** @file
 * @brief 刚分配的一张页归调用者。映射到用户空间时换一次归属，撤销映射时再换回来。
 */
#include "memory.h"

/** @brief 普通页池第一张页的物理地址。更低的内存不参与这里的分配。 */
#define FIRST UINT64_C(0x86023000)
/** @brief 普通页池的物理地址上界，最后一张页从 END - PAGE_BYTES 开始。 */
#define END UINT64_C(0x90000000)
/** @brief 物理区间 [FIRST, END) 能容纳的整页数，也是归属表的长度。 */
#define PAGE_COUNT ((END - FIRST) / PAGE_BYTES)

/** @brief 每张页对应一个非零归属编号或 0（空闲）。启动时 BSS 清零，整池可用。 */
static uint32_t owners[PAGE_COUNT];
/** @brief 下次搜索的起始下标，开机时为 0。它是提示，所指的页仍可能在用。 */
static size_t next;

/**
 * @brief 把物理页首换成内核可直接读写的高半区地址。
 * @param pa 普通页池中的页首物理地址，单位为字节。
 * @return 越界或未按页对齐返回 NULL。非空只说明存在常驻映射，使用前还得核对归属。
 */
void *kernel_ptr(uintptr_t pa) {
    if (pa < FIRST || pa >= END || pa % PAGE_BYTES != 0)
        return NULL;
    /* 沿用启动时建立的高半区常驻映射，同一张物理页在各空间下都有这个内核地址。 */
    return (void *)(pa + KERNEL_OFFSET);
}

/**
 * @brief 把地址换成归属表的下标，池中第一页对应第 0 格。
 * @param pa 已经确认在池内且按页对齐的物理地址。
 * @return 从 FIRST 到 pa 跨过的整页数。
 */
static size_t index_of(uint64_t pa) {
    /* 先扣掉池首之前的保留内存，这样第一张可分配页正好对应下标 0。 */
    return (pa - FIRST) / PAGE_BYTES;
}

/**
 * @brief 只检查一页的登记状态，不占用也不移交该页。
 * @param pa 待核对的页首物理地址。
 * @param owner 预期的非零归属编号。
 * @return 地址有效、页已分配且编号吻合时返回 true。传 0 不能用来查空闲页。
 */
bool physical_owned(uint64_t pa, uint32_t owner) {
    /* 先验证地址再求下标，防止小于 FIRST 的无符号地址相减后回绕。 */
    return owner != 0 && kernel_ptr(pa) != NULL && owners[index_of(pa)] == owner;
}

/**
 * @brief 从游标开始最多查一圈。找到空闲页要记下领走它的是谁。
 * @param owner 新页的非零归属编号，归还或移交时用它核对。
 * @param out 成功时接收已清零的页首物理地址。
 * @return 成功返回 0。编号为零或输出为空返回 -22，无空闲页返回 -12，失败保留原输出。
 */
int physical_alloc(uint32_t owner, uint64_t *out) {
    if (owner == 0 || out == NULL)
        return -22;

    /* 游标到达池尾就绕回开头，每个下标至多访问一次。 */
    for (size_t checked = 0; checked < PAGE_COUNT; ++checked) {
        size_t i = next;
        next = (next + 1) % PAGE_COUNT;
        if (owners[i] != 0)
            continue;

        uint64_t pa = FIRST + i * PAGE_BYTES;
        /* 先登记归属，再通过高半区的常驻地址清零，最后才交出物理地址。 */
        owners[i] = owner;
        memset(kernel_ptr(pa), 0, PAGE_BYTES);
        *out = pa;
        return 0;
    }
    return -12;
}

/**
 * @brief 归还已停止使用的一页，让下次分配先尝试它。
 * @param pa 页首物理地址。
 * @param owner 当前持有者的非零归属编号。
 * @return 成功返回 0。地址或归属不合法返回 -22，不改记录。
 */
int physical_free(uint64_t pa, uint32_t owner) {
    if (!physical_owned(pa, owner))
        return -22;
    /* 核对成功后才改游标和归属。数据留到下次分配时清零。 */
    next = index_of(pa);
    owners[next] = 0;
    return 0;
}

/**
 * @brief 只改一格归属，保留页中原有的字节。
 * @param pa 要移交的页首物理地址。
 * @param before 必须与当前记录相符的非零编号。
 * @param after 接手这张页的非零编号。
 * @return 成功返回 0。地址或编号不合法返回 -22，不改记录。
 */
int physical_transfer(uint64_t pa, uint32_t before, uint32_t after) {
    if (after == 0 || !physical_owned(pa, before))
        return -22;
    /* 若先释放再分配，清零时就会抹掉已经装进来的指令。 */
    owners[index_of(pa)] = after;
    return 0;
}

/**
 * @brief 给接口调用者分配一张 4 KiB 的零页。
 * @param out 对齐、可写的内核变量地址，成功时接收物理页首，失败不改。
 * @return 成功返回 0。空输出返回 -22，页池耗尽返回 -12。
 */
int32_t oslab_page_alloc(uint64_t *out) {
    /* 公开接口把新页记在调用者名下，建立用户映射时才把归属转给空间。 */
    return physical_alloc(PAGE_CALLER, out);
}

/**
 * @brief 归还调用者手里的普通页。已映射的页要先撤销映射拿回归属。
 * @param pa 从分配或撤销映射接口获得的页首物理地址，成功归还后停止访问。
 * @return 成功返回 0。非法地址、重复归还或页不归调用者时返回 -22。
 */
int32_t oslab_page_free(uint64_t pa) {
    /* 只接收已归调用者的页，仍挂在用户页表上的数据页不能直接归还。 */
    return physical_free(pa, PAGE_CALLER);
}
