/** @file
 * @brief 用普通物理页为 GPU 和键盘提供 DMA 缓冲区。
 */
#include <oslab/virtio_gpu.h>
#include "memory.h"

/** @brief 内核保管的一次连续页分配记录。单核 S 态串行操作，轮询期间不允许重入。
 * 驱动只拿到字段副本。租约有效时，CPU 和设备看到的是两种地址下的同一片物理内存。
 */
struct dma_lease {
    /** @brief 下一份仍未归还的租约，尾节点用 NULL 结束。 */
    struct dma_lease *next;
    /** @brief 本次分配的非零编号，只作比较。即使页面和节点地址被复用，旧编号也不会重新生效。 */
    void *cookie;
    /** @brief 连续物理页的起始字节地址，写入设备描述符时从这里计算。 */
    uint64_t pa;
    /** @brief 实际占用的物理页数，归还时连同最后一页的余量一起释放。 */
    size_t count;
    /** @brief 调用者申请的有效字节数。页尾对齐多出的部分不能交给设备。 */
    size_t bytes;
    /** @brief 为真时设备可能仍在读写。完成或复位之前不能把这些页交给另一个使用者。 */
    bool pinned;
};

/** @brief 所有有效租约的链表头。回调用表头变量的地址识别这一组分配，增删节点不影响该地址。 */
static struct dma_lease *leases;
/** @brief 下一个可分配的编号。从 1 起，回绕到 0 后拒绝新请求，防止旧句柄命中新租约。 */
static uintptr_t next_id = 1;

/** @brief 给设备预留一段已清零的连续页，并把租约插到表头。
 * @param bytes 有效长度，单位为字节。至少 1，向上取整到整页时不能溢出。
 * @param alignment 物理首地址必须是这个字节数的整数倍，至少一页。
 * @return 初始归 CPU 使用的租约。编号用尽、参数不合规、堆或连续页不足时返回 NULL。
 */
static struct dma_lease *allocate(size_t bytes, size_t alignment) {
    if (!next_id || !bytes || bytes > SIZE_MAX - (PAGE_BYTES - 1) || alignment < PAGE_BYTES)
        return NULL;
    struct dma_lease *p = oslab_heap_alloc(sizeof(*p), 0);
    if (p == NULL)
        return NULL;
    /* 字节数向上取整，记录仍保留原长度。申请 4097 字节会占两页，第二页只有一个字节可用。 */
    size_t count = (bytes + PAGE_BYTES - 1) / PAGE_BYTES;
    uint64_t pa;
    if (physical_alloc_run(PAGE_DMA, count, alignment, &pa) != 0) {
        /* 页池没有合适的连续区间，退掉先前在堆上申请的节点，链表还没动。 */
        oslab_heap_free(p);
        return NULL;
    }
    /* 两种资源都拿到后才消耗编号。未列出的 pinned 自动初始化为 false。 */
    *p = (struct dma_lease){
        .next = leases, .cookie = (void *)next_id++, .pa = pa,
        .count = count, .bytes = bytes
    };
    leases = p;
    return p;
}

/** @brief 沿内核链表寻找还有效的分配。
 * @param cookie 驱动交还的编号，不能当作指向节点的地址。
 * @return 编号匹配的节点，已经归还或编号不存在时返回 NULL。
 */
static struct dma_lease *find_lease(void *cookie) {
    /* 只沿本表的 next 走，不解引用外部传来的 cookie。 */
    for (struct dma_lease *p = leases; p; p = p->next)
        if (p->cookie == cookie)
            return p;
    return NULL;
}

/** @brief 固定整段物理页，在设备可能访问期间禁止归还。实际读写的是队列中已提交的区间。
 * @param p 由当前租约表查到的节点。
 * @return 成功返回 true。节点不存在或上次借出还没结束时返回 false。
 */
static bool pin(struct dma_lease *p) {
    if (p == NULL || p->pinned)
        return false;
    /* 使此前的内存读写排在随后的写之前。固定后再填的描述符仍要在发布时单独排序。 */
    __asm__ volatile("fence rw, w" ::: "memory");
    p->pinned = true;
    return true;
}

/** @brief 解除固定，允许归还这段物理页。固定期间各槽的读写次序仍由驱动按请求管理。
 * @param p 交给设备的租约。空指针或未固定的租约不改变状态。
 * @pre 整段都不再供设备访问。未提交即可回滚，已经提交须等待完成或复位，超时不能视为完成。
 */
static void unpin(struct dma_lease *p) {
    if (p == NULL || !p->pinned)
        return;
    /* 先读到完成标记，之后才读设备写回的内容。内存屏障本身不会等待设备。 */
    __asm__ volatile("fence r, rw" ::: "memory");
    p->pinned = false;
}

/** @brief 把租约内的一段字节换算成设备能使用的物理地址。
 * @param p 当前有效租约，固定期间也能查。
 * @param offset 从申请起点算起的字节数。
 * @param bytes 非零长度，整个区间须落在申请的有效字节内。
 * @param[out] out 成功时接收物理起点，失败时不改写。
 * @return 区间有效且输出位置非空时返回 true。
 */
static bool address(const struct dma_lease *p, size_t offset, size_t bytes, uint64_t *out) {
    /* 先确认偏移没有越界才做减法，避免 offset + bytes 在比较前回绕。 */
    if (p == NULL || out == NULL || bytes == 0 || offset > p->bytes || bytes > p->bytes - offset)
        return false;
    *out = p->pa + offset;
    return true;
}

/** @brief 完整归还一段连续页，再从内核链表摘下租约。
 * @param p 表中归 CPU 使用的节点。成功后该指针立即失效。
 * @return 已归还返回 true。空节点、设备占用或页池拒绝归还时返回 false，保留原记录。
 */
static bool release(struct dma_lease *p) {
    if (p == NULL || p->pinned)
        return false;
    /* 页池还要核对每页归属。保留节点直到整段页面都归还成功。 */
    if (physical_free_run(p->pa, p->count, PAGE_DMA) != 0)
        return false;
    /* slot 指向前一个节点的 next。删除第一个节点时它指向表头。 */
    struct dma_lease **slot = &leases;
    while (*slot != p)
        slot = &(*slot)->next;
    *slot = p->next;
    oslab_heap_free(p);
    return true;
}

/** @brief 为显卡或键盘创建一份驱动可持有的租约副本。
 * @param ctx 与回调表一起取得的上下文。
 * @param bytes 申请的有效字节数，必须大于 0。
 * @param alignment 物理起点的对齐字节数，至少 4096。
 * @param[out] out 非空的驱动记录，成功时一次写入。
 * @return 成功返回 true。上下文不匹配、输出为空或分配失败返回 false。
 */
static bool gpu_allocate(void *ctx, size_t bytes, size_t alignment, struct oslab_vgpu_lease *out) {
    if (ctx != &leases || out == NULL)
        return false;
    struct dma_lease *p = allocate(bytes, alignment);
    if (p == NULL)
        return false;
    /* 同一段连续页。CPU 沿用实验四的高地址映射，设备用物理地址。 */
    *out = (struct oslab_vgpu_lease){ctx, p->cookie, kernel_ptr(p->pa), bytes, p->pa};
    return true;
}

/** @brief 从驱动副本找到内核持有的原始记录。
 * @param ctx 取得回调表时保存的上下文。
 * @param view 驱动交还的租约，编号、长度和两种地址都应保持原样。
 * @return 校验通过时借用内核节点，过期、改动过或属于其他表的记录返回 NULL。
 */
static struct dma_lease *gpu_lease(void *ctx, const struct oslab_vgpu_lease *view) {
    if (ctx != &leases || view == NULL || view->owner != ctx)
        return NULL;
    /* 只认内核保存的原始字段，不能凭副本中的地址选择待释放的页。 */
    struct dma_lease *p = find_lease(view->cookie);
    if (!p || kernel_ptr(p->pa) != view->cpu || p->bytes != view->bytes || p->pa != view->gpa)
        return NULL;
    return p;
}

/** @brief 验证副本，再把页面固定给设备。
 * @param ctx 原回调上下文。
 * @param p 驱动保存的有效租约。
 * @return 首次交给设备返回 true，重复固定或副本无效返回 false。
 */
static bool gpu_pin(void *ctx, struct oslab_vgpu_lease *p) {
    /* 校验副本后再改内核记录，防止设备沿用一份已经释放的旧副本。 */
    return pin(gpu_lease(ctx, p));
}

/** @brief 设备已停止访问后解除固定，无效副本不影响其他租约。
 * @param ctx 原回调上下文。
 * @param p 确定没有在途请求的租约，包括尚未提交就回滚的情形。
 */
static void gpu_unpin(void *ctx, struct oslab_vgpu_lease *p) {
    /* 即使副本失效，传给 unpin 的也只会是空指针，不会误改另一份租约。 */
    unpin(gpu_lease(ctx, p));
}

/** @brief 驱动按字节区间查询来宾物理地址。
 * @param ctx 原回调上下文。
 * @param p 未归还的租约副本。
 * @param offset 相对于申请起点的字节偏移。
 * @param bytes 设备将访问的非零字节数。
 * @param[out] out 成功时写入首字节的物理地址。
 * @return 副本有效、范围在申请内且能写出结果时为 true。
 */
static bool gpu_gpa(void *ctx, const struct oslab_vgpu_lease *p, size_t offset, size_t bytes,
                    uint64_t *out) {
    /* 先核对整份租约，再检查其中这一段，两个范围都合法才写回地址。 */
    return address(gpu_lease(ctx, p), offset, bytes, out);
}

/** @brief 归还物理页并作废驱动手里的副本。
 * @param ctx 原回调上下文。
 * @param[in,out] p 可写租约。成功时清零，失败时保留供驱动重试。
 * @return 只有释放页和内核记录都成功时才返回 true。
 */
static bool gpu_release(void *ctx, struct oslab_vgpu_lease *p) {
    if (!release(gpu_lease(ctx, p)))
        return false;
    /* 清零当前副本。即便还有另一份副本，链表里也已经没有这个编号。 */
    memset(p, 0, sizeof(*p));
    return true;
}

/** @brief 等待设备时只停顿一条指令。驱动仍独占队列，切到别的任务可能再次进入同一驱动。
 * @param ctx 为适配统一的回调签名保留，在这里不访问租约表。
 */
static void poll_yield(void *ctx) {
    /* 操作和上下文成对使用，不从另一个驱动借用回调。 */
    (void)ctx;
    __asm__ volatile("nop");
}

/** @brief 显卡和键盘共用的六个操作。静态存放，驱动跨多次请求保存这张表的地址仍然有效。 */
static const struct oslab_vgpu_dma_ops gpu_ops = {
    gpu_allocate, gpu_pin, gpu_unpin, gpu_gpa, gpu_release, poll_yield
};

/** @brief 将操作表和租约表配对交给驱动。
 * @param[out] context 非空的指针槽，接收表头变量的地址，每次回调都要原样传回。
 * @return 静态操作表的地址。输出位置为空时返回 NULL。
 */
const struct oslab_vgpu_dma_ops *oslab_dma_ops(void **context) {
    if (context == NULL)
        return NULL;
    /* 传的是表头变量的地址。即使链表目前为空，驱动拿到的上下文也不会是 NULL。 */
    *context = &leases;
    return &gpu_ops;
}
