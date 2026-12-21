/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 将输入设备的两条队列接入内核已有的 DMA 回调表。
 */
#include <oslab/graphics.h>
#include <oslab/input.h>

/**
 * @brief 为输入队列借用内核已有的 DMA 分配服务。每个实例保存两份原始租约。
 * @param ctx 当前输入实例，在租约归还前须保持地址不变。
 * @param bytes 请求的可用字节数。
 * @param alignment 按字节计的起点对齐要求。
 * @param out 成功时写入输入驱动能识别的租约视图，失败时不改。
 * @return 成功返回 true。两个槽都已占用或内核分配失败返回 false。
 */
static bool allocate(void *ctx, size_t bytes, size_t alignment, struct oslab_vinput_lease *out) {
    struct oslab_input *input = ctx;
    for (size_t i = 0; i < 2; ++i) {
        struct oslab_vgpu_lease *lease = &input->queues[i];
        /* 每个非空 cpu 指针都代表一份尚未归还的租约，不能给另一条队列复用。 */
        if (lease->cpu)
            continue;
        if (!input->ops->allocate(input->context, bytes, alignment, lease))
            return false;
        /* 输入租约的 cookie 指向原始租约，cpu 字段指向实际内存。后续固定和释放都靠它找回原始凭据。 */
        *out = (struct oslab_vinput_lease){lease, lease->cpu, lease->bytes, lease->gpa};
        return true;
    }
    return false;
}

/**
 * @brief 固定一次队列内存，使设备使用期间页和映射保持有效。
 * @param ctx 保存内核 DMA 服务的输入实例。
 * @param view 由本实例分配的输入租约视图。
 * @return 内核成功固定时返回 true，此后须配对一次 unpin。失败返回 false。
 */
static bool pin(void *ctx, struct oslab_vinput_lease *view) {
    struct oslab_input *input = ctx;
    /* 内核分配器只认原始租约，通过 cookie 找回它，不能把输入视图当成原始结构体。 */
    struct oslab_vgpu_lease *lease = view->cookie;
    return input->ops->pin(input->context, lease);
}

/**
 * @brief 结束一次成功的固定。调用者须先确认设备已停止访问这条队列。
 * @param ctx 当前输入实例。
 * @param view 曾在本实例上成功固定且尚未解除固定的视图。
 */
static void unpin(void *ctx, struct oslab_vinput_lease *view) {
    struct oslab_input *input = ctx;
    /* 解除固定和归还内存是两个步骤，原始租约还要留给 release。 */
    input->ops->unpin(input->context, view->cookie);
}

/**
 * @brief 检查一段队列内存是否在租约范围内，并取得设备可用的物理地址。
 * @param ctx 当前输入实例。
 * @param view 仍然有效的输入租约。
 * @param offset 从租约起点算起的字节偏移。
 * @param bytes 设备将访问的字节数。
 * @param out 成功时接收区间起点的 guest 物理地址。
 * @return 原样返回内核地址转换结果，无法覆盖整个区间时返回 false。
 */
static bool gpa(void *ctx, const struct oslab_vinput_lease *view, size_t offset,
                size_t bytes, uint64_t *out) {
    struct oslab_input *input = ctx;
    /* 交给分配器核对整个子区间，避免把 CPU 侧虚拟地址直接交给设备。 */
    return input->ops->gpa(input->context, view->cookie, offset, bytes, out);
}

/**
 * @brief 归还已经结束设备访问的队列内存。
 * @param ctx 当初分配这块内存的输入实例。
 * @param view 未固定或已解除固定的输入租约视图，成功时和原始租约一起清空。
 * @return 内核收回成功返回 true，失败返回 false，保留凭据供稍后重试。
 */
static bool release(void *ctx, struct oslab_vinput_lease *view) {
    struct oslab_input *input = ctx;
    struct oslab_vgpu_lease *lease = view->cookie;
    if (!input->ops->release(input->context, lease))
        return false;
    /* 确认内核收回后才让原始槽重新可用，并清除视图，防止沿用失效地址。 */
    *lease = (struct oslab_vgpu_lease){0};
    *view = (struct oslab_vinput_lease){0};
    return true;
}

/**
 * @brief 向设备发布可用缓冲之前，约束 CPU 对共享内存的访问顺序。
 * @param ctx 输入实例，固定平台的屏障无需读取实例状态。
 * @param p 涉及本次交接的队列租约。
 * @param offset 相对租约起点的字节偏移。
 * @param bytes 要交给设备的区间字节数。
 */
static void sync_device(void *ctx, const struct oslab_vinput_lease *p, size_t offset, size_t bytes) {
    (void)ctx;
    (void)p;
    (void)offset;
    (void)bytes;
    /* 本机 RAM 的缓存一致，屏障作用于访存顺序，无需逐段刷缓存。保证前面的读写先于后续写入。 */
    __asm__ volatile("fence rw, w" ::: "memory");
}

/**
 * @brief 在 CPU 消费设备写入的数据时建立读屏障。
 * @param ctx 输入实例，屏障本身不读取实例状态。
 * @param p 设备刚写入的队列租约。
 * @param offset 相对租约起点的字节偏移。
 * @param bytes 准备读取的区间字节数。
 */
static void sync_cpu(void *ctx, const struct oslab_vinput_lease *p, size_t offset, size_t bytes) {
    (void)ctx;
    (void)p;
    (void)offset;
    (void)bytes;
    /* 缓存一致的 RAM 无需逐段失效缓存。让屏障前的读取先于后续读写，配合驱动检查完成序号。 */
    __asm__ volatile("fence r, rw" ::: "memory");
}

/**
 * @brief 轮询设备状态时执行一次平台等待提示，具体等待方式由共享 DMA 服务决定。
 * @param ctx 当前输入实例，回调时传回与服务配套的内核上下文。
 */
static void poll_yield(void *ctx) {
    struct oslab_input *input = ctx;
    /* 驱动传来的是输入实例，内核服务需要原始分配器上下文。 */
    input->ops->yield(input->context);
}

/** @brief 整个运行期共用的输入 DMA 回调表。具体设备的两份租约和上下文由传入的实例区分。 */
static const struct oslab_vinput_dma_ops shared = {
    allocate, pin, unpin, gpa, sync_device, sync_cpu, release, poll_yield
};

/**
 * @brief 检查输入设备并通过共享 DMA 回调启动事件队列与状态队列。
 * @param input 首次使用前清零，启动后直到成功停止须始终保留在原地址。
 * @param registers 设备独占的 4096 字节寄存器窗口，按 4 字节对齐并保持映射。
 * @param source 键盘传 1，指针设备传 2。
 * @return 成功返回 true。参数、能力、回调或初始化检查失败返回 false。若 ops 仍非空，保留实例并重试停止。
 */
bool oslab_input_start(struct oslab_input *input, volatile uint32_t *registers, uint16_t source) {
    if (!input || !registers || input->ops || (source != 1 && source != 2))
        return false;
    /* 键盘和指针设备可能有同一设备类型号。键盘还要能报告编号为 30 的 A 键。 */
    if (source == 1 && !oslab_vinput_has_key(registers, 30))
        return false;
    /* 启动前核对所需的全部回调，特别是出错时仍需调用的解除固定和释放操作。 */
    const struct oslab_vgpu_dma_ops *ops = oslab_dma_ops(&input->context);
    if (!ops || !ops->allocate || !ops->pin || !ops->unpin || !ops->gpa ||
        !ops->release || !ops->yield)
        return false;
    /* 先保存回调，再把 input 本身交给底层驱动作为 ctx。初始化一半失败时也能找到所持的租约。 */
    input->ops = ops;
    input->source = source;
    if (oslab_vinput_init(&input->device, registers, &shared, input))
        return true;
    /* 已经发布过队列时，必须先确认完成复位。失败后仍保留 input。 */
    (void)oslab_input_stop(input);
    return false;
}

/**
 * @brief 确认设备和两条队列复位后收回资源，允许在启动失败后重试清理。
 * @param input 启动时的原实例，寄存器和回调须保持有效。
 * @return 成功或已停止返回 true，空指针或清理失败返回 false，失败时保留剩余资源。
 */
bool oslab_input_stop(struct oslab_input *input) {
    if (!input)
        return false;
    if (input->ops) {
        /* 还未登记窗口时没有已发布的队列。否则必须顺利关停，才能清除 ops 表示实例已停用。 */
        if (input->device.registers && !oslab_vinput_shutdown(&input->device))
            return false;
        input->ops = NULL;
    }
    return true;
}

/**
 * @brief 非阻塞地收取已经到达的原始事件。每次限制工作量，未结束的组留到后续轮询。
 * @param input 成功启动、仍在原地址的输入实例。
 * @param events 持续保存完整更新和当前未完成更新的队列。
 * @return 返回本次取得的原始事件数，范围为 0 到 32。空指针、无数据或驱动停止读取时可返回 0。
 */
size_t oslab_input_poll(struct oslab_input *input, struct oslab_input_events *events) {
    if (!input || !events)
        return 0;
    struct oslab_vinput_event raw;
    size_t n = 0;
    /* 每条原始记录都参与分组。收到了按键却还没收到 SYN_REPORT 时，n 已增加，可读条数仍可能是 0。 */
    while (n < 32 && oslab_vinput_next(&input->device, &raw)) {
        oslab_input_push(events, raw, input->source);
        ++n;
    }
    return n;
}
