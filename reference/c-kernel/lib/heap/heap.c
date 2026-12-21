/** @file
 * @brief 在固定的 16 MiB 内核堆上按字节分配和回收。
 *
 * 可以从 oslab_heap_alloc() 里的 13 字节例子读起。再看 oslab_heap_free()
 * 怎样找回原来的整块，最后看 insert_and_coalesce() 怎样合并空闲区。
 * 链表的中断保护见 heap_port.h。实验四的物理页分配器另管普通页池。
 */
#include <oslab/framework.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "heap_port.h"
#include "layout.h"

/** @brief 每个块的起点至少按 16 字节对齐。RV64 上一个长度和一个指针正好占 16 字节。 */
#define OSLAB_HEAP_BLOCK_ALIGNMENT ((size_t)16)

/** @brief 已分配块头的固定标记，高字节在前读作 OSLABHEA。释放前用来核对记录。 */
#define OSLAB_HEAP_HEADER_MAGIC UINT64_C(0x4f534c4142484541)
/** @brief 堆布局约定的一页字节数，用与地址等宽的整数计算边界。 */
#define OSLAB_HEAP_PAGE_SIZE ((uintptr_t)OSLAB_HEAP_LAYOUT_PAGE_SIZE)
/** @brief 初始化时至少要有一整页已经映射，单次申请的长度仍可小到一个字节。 */
#define OSLAB_HEAP_MINIMUM_BYTES OSLAB_HEAP_PAGE_SIZE

/** @brief 空闲块自己存放链表节点，节点地址就是块起点。链表按地址从低到高排列。 */
struct oslab_free_block {
    size_t size;  /**< 整块字节数，包含存放此节点的空间。 */
    struct oslab_free_block *next;  /**< 下一个地址更高的空闲块，末节点为 NULL。 */
};

/** @brief 已分配块的记录，紧挨着返回地址之前的 24 字节。对齐填充可能在它前面。 */
struct oslab_allocation_header {
    uintptr_t block_start;  /**< 从空闲链表切走的起点，可能早于本块头。 */
    size_t span;            /**< 从块首到下一块之前的总字节数，包含头部和填充。 */
    uint64_t magic;         /**< 分配时写入的标记。释放时先清除，再把块首改成空闲节点。 */
};

_Static_assert(sizeof(size_t) == 8U, "the kernel-heap ABI requires RV64 size_t");
_Static_assert(sizeof(struct oslab_free_block) == OSLAB_HEAP_BLOCK_ALIGNMENT,
               "free-list nodes must preserve the minimum block alignment");

/** @brief 初始化后堆区首字节的内核虚拟地址，不随链表头的移动而改变。 */
static uintptr_t heap_start;
/** @brief 已映射堆区的虚拟地址上界，最后一个可用字节是 heap_end - 1。 */
static uintptr_t heap_end;
/** @brief 当前最低地址的空闲块。初始化后若为 NULL，表示没有可用空闲块。 */
static struct oslab_free_block *free_list;
/** @brief 初值为 false。布置好第一个空闲节点后置 true，防止重复初始化覆盖已分配的块。 */
static bool heap_initialized;

/* 链接符号的地址就是边界。不要读取这些地址上的内容来取边界值。 */
/** @brief 链接脚本为内核堆保留的首个虚拟地址。 */
extern unsigned char __kernel_heap_start[];
/** @brief 启动页表实际映射给堆的区间末端，不包含这个地址。 */
extern unsigned char __kernel_heap_usable_end[];
/** @brief 堆的整个预留区间的虚拟地址上界，实际可用范围不能超过它。 */
extern unsigned char __kernel_heap_reserved_end[];

/**
 * @brief 判断能否以掩码实现指定的对齐。
 * @param value 按字节计的候选对齐值。
 * @return 恰好有一个二进制位为 1 时返回 true，零返回 false。
 */
static bool is_power_of_two(size_t value)
{
    /* 减一会清掉最低的一个 1 并把更低位变成 1。若与原值按位与为零，就没有更高的 1。 */
    return value != 0U && (value & (value - 1U)) == 0U;
}

/**
 * @brief 把地址向上取整到指定边界，已经对齐的地址不动。
 * @param value 待对齐的地址，例如留好块头后的最早可用地址。
 * @param alignment 字节对齐值，调用前已确认是 2 的幂。
 * @param result 成功时接收取整后的地址。
 * @return 成功返回 true。加法会回绕时返回 false，不修改输出。
 */
static bool align_up(uintptr_t value, size_t alignment, uintptr_t *result)
{
    uintptr_t mask = (uintptr_t)alignment - 1U;

    /* 加法若绕回低地址，后面用块末尾作比较就会误判为放得下。 */
    if (value > UINTPTR_MAX - mask) {
        return false;
    }
    /* 加上 mask 后清低位。例如 16 字节对齐时加 15 再抹去低四位。 */
    *result = (value + mask) & ~mask;
    return true;
}

/**
 * @brief 把整个堆区登记为一块空闲内存，初始链表只有一个节点。
 * @param start 已映射且可写的堆首虚拟地址。
 * @param end 已映射区间的上界，区间不含该地址。
 * @return 两端按块对齐且至少能存下一个节点时建立链表并返回 true，否则不改全局状态并返回 false。
 */
static bool initialize_region(uintptr_t start, uintptr_t end)
{
    struct oslab_free_block *initial;
    /* 先检查端点顺序再做无符号减法，避免把倒置的区间误判为很长的空闲块。 */
    if ((start & (OSLAB_HEAP_BLOCK_ALIGNMENT - 1U)) != 0U ||
        (end & (OSLAB_HEAP_BLOCK_ALIGNMENT - 1U)) != 0U ||
        end <= start || end - start < sizeof(*initial)) {
        return false;
    }
    heap_start = start;
    heap_end = end;
    /* 节点放在堆区内部，长度包含节点本身。初始化无需向尚未就绪的堆申请内存。 */
    initial = (struct oslab_free_block *)start;
    initial->size = (size_t)(end - start);
    initial->next = NULL;
    free_list = initial;
    heap_initialized = true;
    return true;
}

/**
 * @brief 启动汇编建立高半区映射后调用一次，从链接符号取得堆边界并建立空闲链表。
 * @return 首次初始化成功返回 true。布局错误或重复调用返回 false，保留原有分配。
 */
bool oslab_heap_initialize(void)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    bool initialized = false;

    /* 预留范围决定哪些物理页不能分给别人。真正能用到哪里，要看映射的末尾。 */
    if (!heap_initialized) {
        uintptr_t start = (uintptr_t)__kernel_heap_start;
        uintptr_t usable_end = (uintptr_t)__kernel_heap_usable_end;
        uintptr_t reserved_end = (uintptr_t)__kernel_heap_reserved_end;
        /* 先比对预留范围，再用可用末端作上界。末端必须落在完整页的边界上。 */
        if (start == (uintptr_t)OSLAB_HEAP_LAYOUT_VIRT_START &&
            reserved_end == (uintptr_t)OSLAB_HEAP_LAYOUT_VIRT_RESERVED_END &&
            usable_end >= start + OSLAB_HEAP_MINIMUM_BYTES &&
            usable_end <= reserved_end &&
            (usable_end & (OSLAB_HEAP_PAGE_SIZE - 1U)) == 0U) {
            initialized = initialize_region(start, usable_end);
        }
    }
    oslab_heap_irq_restore(saved_sie);
    return initialized;
}

/**
 * @brief 从链表头开始，找到第一个能容纳块头、对齐填充和请求内容的空闲块。
 *
 * 例如，块起点已经按 16 字节对齐，申请 13 字节，要求 16 字节对齐。
 * 在 RV64 上，块头占 24 字节。按下面的偏移摆放，下一块仍从 16 的倍数开始。
 *
 * @verbatim
 * 0       8                       32           45   48
 * |  pad  |        header         |  payload   |pad | next ...
 * @endverbatim
 *
 * 返回的是偏移 32 的地址。释放时要从偏移 0 开始归还整整 48 字节。
 *
 * @param size 需要的字节数，必须大于零。返回的内存未经初始化。
 * @param alignment 返回地址的字节对齐。传 0 采用默认值 16，否则须为 16 到 4096 之间的 2 的幂。
 * @return 成功返回至少可用 size 字节的首指针。堆未就绪、参数无效或无块能容纳请求时返回 NULL。
 */
void *oslab_heap_alloc(size_t size, size_t alignment)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    struct oslab_free_block *previous = NULL;
    struct oslab_free_block *block = free_list;
    void *answer = NULL;
    /* 只有 0 表示采用默认对齐。显式传入小于 16 的正数也会被下面的检查拒绝。 */
    if (alignment == 0U) {
        alignment = OSLAB_KERNEL_HEAP_DEFAULT_ALIGNMENT;
    }
    if (!heap_initialized || size == 0U ||
        alignment < OSLAB_KERNEL_HEAP_DEFAULT_ALIGNMENT ||
        alignment > OSLAB_KERNEL_HEAP_MAX_ALIGNMENT ||
        !is_power_of_two(alignment)) {
        goto out;
    }

    /* 先在局部变量里算好所有边界。放不下就试下一块，不必把改过的链表再复原。 */
    while (block != NULL) {
        uintptr_t block_start = (uintptr_t)block;
        uintptr_t block_end;
        uintptr_t header_base;
        uintptr_t payload;
        uintptr_t payload_end;
        uintptr_t used_end;
        size_t consumed;
        size_t suffix;
        /* 计算块末和预留头部时都要先检查加法，把无符号回绕排除在容量判断之外。 */
        if (block->size > UINTPTR_MAX - block_start) {
            goto next;
        }
        block_end = block_start + block->size;
        if (block_start > UINTPTR_MAX - sizeof(struct oslab_allocation_header)) {
            goto next;
        }

        /* 先留出头部，再按调用者要求对齐返回地址。 */
        header_base = block_start + sizeof(struct oslab_allocation_header);
        if (!align_up(header_base, alignment, &payload) ||
            size > UINTPTR_MAX - payload) {
            goto next;
        }

        /* 下一块只需要按 16 字节对齐。 */
        payload_end = payload + size;
        if (!align_up(payload_end, OSLAB_HEAP_BLOCK_ALIGNMENT, &used_end) ||
            used_end > block_end) {
            goto next;
        }

        /* 尾巴放不下链表节点时，也记入本次分配，随整块一起归还。 */
        suffix = (size_t)(block_end - used_end);
        if (suffix < sizeof(struct oslab_free_block)) {
            used_end = block_end;
            suffix = 0U;
        }
        consumed = (size_t)(used_end - block_start);

        /* 有剩余就把链表节点移到尾部，否则摘下整个节点。 */
        if (suffix != 0U) {
            struct oslab_free_block *replacement =
                (struct oslab_free_block *)used_end;
            replacement->size = suffix;
            replacement->next = block->next;
            /* 切走原块的前段后，原先指向它的链接要指向新节点。链表头没有 previous。 */
            if (previous == NULL) {
                free_list = replacement;
            } else {
                previous->next = replacement;
            }
        } else if (previous == NULL) {
            free_list = block->next;
        } else {
            previous->next = block->next;
        }

        {
            /* 空闲节点的 next 已经读完，现在才能在这段空间里写块头。
             * 对齐跳过的字节留在头部之前，释放时从 payload 直接退一个头就能找到记录。 */
            struct oslab_allocation_header *header =
                (struct oslab_allocation_header *)(payload - sizeof(*header));
            header->block_start = block_start;
            header->span = consumed;
            header->magic = OSLAB_HEAP_HEADER_MAGIC;
        }
        answer = (void *)payload;
        goto out;

next:
        /* 只有本块放不下才前移两个游标，下轮仍能改写指向候选块的那条链接。 */
        previous = block;
        block = block->next;
    }

/* 成功、参数错误和空间不足都从这里恢复进入函数前的中断状态。 */
out:
    oslab_heap_irq_restore(saved_sie);
    return answer;
}

/**
 * @brief 按地址插入空闲链表，并尝试合并左右两块相邻的空闲区。
 * @param released 已填好 size 的整块起点，尚未入链。调用期间保持 S 态中断关闭。
 */
static void insert_and_coalesce(struct oslab_free_block *released)
{
    struct oslab_free_block *previous = NULL;
    struct oslab_free_block *current = free_list;
    /* 退出循环时 previous 在新块左边，current 在右边。两者任一都可能为空。 */
    while (current != NULL && (uintptr_t)current < (uintptr_t)released) {
        previous = current;
        current = current->next;
    }
    /* 先把新块接在两个邻居之间。插到最前面时要修改链表头。 */
    released->next = current;
    if (previous == NULL) {
        free_list = released;
    } else {
        previous->next = released;
    }

    /* 先把右邻居并到 released，再试左邻居。这样连成一片的三块也能一次合好。 */
    if (current != NULL &&
        (uintptr_t)released + released->size == (uintptr_t)current) {
        released->size += current->size;
        released->next = current->next;
    }
    if (previous != NULL &&
        (uintptr_t)previous + previous->size == (uintptr_t)released) {
        previous->size += released->size;
        previous->next = released->next;
    }
}

/**
 * @brief 按原始分配记录归还整块内存，包括块头和两端的对齐填充。
 * @param pointer 本堆分配且尚未归还的原指针。NULL 无操作。归还后不可再访问原内存。
 */
void oslab_heap_free(void *pointer)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    if (heap_initialized && pointer != NULL) {
        uintptr_t payload = (uintptr_t)pointer;
        /* 先保证能在堆内向前退一个块头。调用者仍须提供原指针，检查无法验证任意指针。 */
        if (payload >= heap_start + sizeof(struct oslab_allocation_header) &&
            payload < heap_end) {
            struct oslab_allocation_header *header =
                (struct oslab_allocation_header *)(payload - sizeof(*header));
            /* 先查块首是否在范围内，再用剩余容量限制跨度，避免把溢出后的块末误作有效地址。 */
            if (header->magic == OSLAB_HEAP_HEADER_MAGIC &&
                header->block_start >= heap_start &&
                header->block_start <= heap_end &&
                header->span >= sizeof(struct oslab_free_block) &&
                header->span <= heap_end - header->block_start) {
                struct oslab_free_block *released;
                uintptr_t block_start = header->block_start;
                size_t span = header->span;

                /* 写链表节点可能覆盖原来的块头，先把块首和跨度取出来。 */
                header->magic = 0U;
                released = (struct oslab_free_block *)block_start;
                released->size = span;
                insert_and_coalesce(released);
            }
        }
    }
    oslab_heap_irq_restore(saved_sie);
}

/**
 * @brief 查询初始化时登记的堆总容量，分配、切块和合并都不改变它。
 * @return 初始化前返回 0，之后返回包含块头和填充开销在内的总字节数。
 */
size_t oslab_heap_usable_bytes(void)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    /* 只读初始化时登记的两端，不遍历空闲链表。已经分配出去的部分也计入容量。 */
    size_t bytes = heap_initialized ? (size_t)(heap_end - heap_start) : 0U;
    oslab_heap_irq_restore(saved_sie);
    return bytes;
}
