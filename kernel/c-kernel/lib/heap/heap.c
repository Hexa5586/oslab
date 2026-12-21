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

/* 空闲块开头要放下一个长度和一个指针。在 RV64 上共占 16 字节。 */
#define OSLAB_HEAP_BLOCK_ALIGNMENT ((size_t)16)

/* 分配时写入块头的标记，按高字节在前的顺序拼成 OSLABHEA。 */
#define OSLAB_HEAP_HEADER_MAGIC UINT64_C(0x4f534c4142484541)
#define OSLAB_HEAP_PAGE_SIZE ((uintptr_t)OSLAB_HEAP_LAYOUT_PAGE_SIZE)
#define OSLAB_HEAP_MINIMUM_BYTES OSLAB_HEAP_PAGE_SIZE

/** 把节点放在空闲块的开头，size 包括这个节点占的字节。链表按地址从低到高排列。 */
struct oslab_free_block {
    size_t size;
    struct oslab_free_block *next;
};

/** 放在返回地址的正前方。对齐时可能跳过几个字节，
 * 因此回收时还得知道从哪里开始、实际切走了多长一段。 */
struct oslab_allocation_header {
    uintptr_t block_start;
    size_t span;
    uint64_t magic;
};

_Static_assert(sizeof(size_t) == 8U, "the kernel-heap ABI requires RV64 size_t");
_Static_assert(sizeof(struct oslab_free_block) == OSLAB_HEAP_BLOCK_ALIGNMENT,
               "free-list nodes must preserve the minimum block alignment");
static uintptr_t heap_start;
static uintptr_t heap_end;
static struct oslab_free_block *free_list;
static bool heap_initialized;

/* 链接符号的地址就是边界。不要读取这些地址上的内容来取边界值。 */
extern unsigned char __kernel_heap_start[];
extern unsigned char __kernel_heap_usable_end[];
extern unsigned char __kernel_heap_reserved_end[];

static bool is_power_of_two(size_t value)
{
    return value != 0U && (value & (value - 1U)) == 0U;
}

/** 向上取到 alignment 的整数倍。调用前已确认 alignment 是 2 的幂。 */
static bool align_up(uintptr_t value, size_t alignment, uintptr_t *result)
{
    uintptr_t mask = (uintptr_t)alignment - 1U;

    /* 加法若绕回低地址，后面用块末尾作比较就会误判为放得下。 */
    if (value > UINTPTR_MAX - mask) {
        return false;
    }
    *result = (value + mask) & ~mask;
    return true;
}

/** 初始状态下，整个区间就是唯一的空闲块。 */
static bool initialize_region(uintptr_t start, uintptr_t end)
{
    struct oslab_free_block *initial;
    if ((start & (OSLAB_HEAP_BLOCK_ALIGNMENT - 1U)) != 0U ||
        (end & (OSLAB_HEAP_BLOCK_ALIGNMENT - 1U)) != 0U ||
        end <= start || end - start < sizeof(*initial)) {
        return false;
    }
    heap_start = start;
    heap_end = end;
    initial = (struct oslab_free_block *)start;
    initial->size = (size_t)(end - start);
    initial->next = NULL;
    free_list = initial;
    heap_initialized = true;
    return true;
}

/** 启动汇编建立高半区映射以后调用一次。拒绝重复初始化，保留活跃分配。 */
bool oslab_heap_initialize(void)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    bool initialized = false;

    /* 预留范围决定哪些物理页不能分给别人。真正能用到哪里，要看映射的末尾。 */
    if (!heap_initialized) {
        uintptr_t start = (uintptr_t)__kernel_heap_start;
        uintptr_t usable_end = (uintptr_t)__kernel_heap_usable_end;
        uintptr_t reserved_end = (uintptr_t)__kernel_heap_reserved_end;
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

/** @brief 从链表头开始，找到第一个能容纳块头、对齐填充和请求内容的空闲块。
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
 */
void *oslab_heap_alloc(size_t size, size_t alignment)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    struct oslab_free_block *previous = NULL;
    struct oslab_free_block *block = free_list;
    void *answer = NULL;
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
            struct oslab_allocation_header *header =
                (struct oslab_allocation_header *)(payload - sizeof(*header));
            header->block_start = block_start;
            header->span = consumed;
            header->magic = OSLAB_HEAP_HEADER_MAGIC;
        }
        answer = (void *)payload;
        goto out;

next:
        previous = block;
        block = block->next;
    }

/* 成功、参数错误和空间不足都从这里恢复进入函数前的中断状态。 */
out:
    oslab_heap_irq_restore(saved_sie);
    return answer;
}

/** 按地址插入空闲链表。只有前后两个邻居可能与新块相连。 */
static void insert_and_coalesce(struct oslab_free_block *released)
{
    struct oslab_free_block *previous = NULL;
    struct oslab_free_block *current = free_list;
    while (current != NULL && (uintptr_t)current < (uintptr_t)released) {
        previous = current;
        current = current->next;
    }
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

/** 只归还分配时取得的原指针。块头检查用于发现不一致，不能用来判定任意指针是否合法。 */
void oslab_heap_free(void *pointer)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    if (heap_initialized && pointer != NULL) {
        uintptr_t payload = (uintptr_t)pointer;
        if (payload >= heap_start + sizeof(struct oslab_allocation_header) &&
            payload < heap_end) {
            struct oslab_allocation_header *header =
                (struct oslab_allocation_header *)(payload - sizeof(*header));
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

/** 只看初始化时的两端。分配、切块和合并都不会改变这个总数。 */
size_t oslab_heap_usable_bytes(void)
{
    uintptr_t saved_sie = oslab_heap_irq_save_disable();
    size_t bytes = heap_initialized ? (size_t)(heap_end - heap_start) : 0U;
    oslab_heap_irq_restore(saved_sie);
    return bytes;
}
