/*
 * Copyright (c) 2006-2023, RT-Thread Development Team
 * SPDX-License-Identifier: Apache-2.0
 * OSLab移植：2D协议布局、命令构造和持久framebuffer更新源自RT-Thread。
 * MMIO队列、DMA HAL和课程接口由本框架接入；上游版本见README/NOTICE。
 */
/** @file
 * @brief Virtio-MMIO GPU 队列协商、二维命令及设备帧租约实现。
 *
 * 可以先沿一幅图像的路径阅读。oslab_vgpu_init 建立队列，oslab_vgpu_present
 * 为图像选择资源、准备像素。每条命令都在 submit 里交给设备，再等待确认。
 * 最后看 oslab_vgpu_shutdown 如何复位设备，并让硬件适配层（HAL）归还内存。
 *
 * 例如输入一张 4×3 的图，调用者只要提供 48 字节。设备要求每条边至少 16 像素，
 * 驱动就重复最右列和最下面一行，形成 16×16 的画面。下一帧即使改成 8×8，
 * 实际输出仍是 16×16，因此可以沿用原来的设备资源。
 */
#include "oslab/virtio_gpu.h"
#include "rtthread_gpu_protocol.h"

#include <limits.h>

/* Virtio-MMIO v2 寄存器字节偏移，访问 uint32_t 寄存器数组时除以 4。 */
/** @brief 识别寄存器。低地址到高地址依次读到 v、i、r、t 才能按 Virtio 窗口访问。 */
#define REG_MAGIC 0x000u
/** @brief MMIO 传输版本。本实现只接受版本 2，按现代分离环方式设置地址。 */
#define REG_VERSION 0x004u
/** @brief 设备类型编号。只有读到 16 才可以把这个窗口交给 GPU 驱动。 */
#define REG_DEVICE_ID 0x008u
/** @brief 读出由 REG_DEVICE_FEATURES_SEL 选中的 32 位设备特性。 */
#define REG_DEVICE_FEATURES 0x010u
/** @brief 选择要读取的特性字。写 1 后可读取位 32 至 63，检查 VERSION_1。 */
#define REG_DEVICE_FEATURES_SEL 0x014u
/** @brief 向设备写入驱动愿意使用的特性子集，本驱动只选 VERSION_1。 */
#define REG_DRIVER_FEATURES 0x020u
/** @brief 选择要写入的特性字。先选 0 清低半部，再选 1 写高半部。 */
#define REG_DRIVER_FEATURES_SEL 0x024u
/** @brief 选择接下来要查询或配置的队列。编号 0 用于控制，1 用于光标。 */
#define REG_QUEUE_SEL 0x030u
/** @brief 当前队列能容纳的最大描述符数，至少需要两个才能组成一对请求和响应。 */
#define REG_QUEUE_NUM_MAX 0x034u
/** @brief 写入实际选用的队列长度，单位为描述符个数。 */
#define REG_QUEUE_NUM 0x038u
/** @brief 完成队列配置后写 1。复位时要为两条队列分别读回 0。 */
#define REG_QUEUE_READY 0x044u
/** @brief 有新请求可取时写入队列编号，提醒设备检查可用环。 */
#define REG_QUEUE_NOTIFY 0x050u
/** @brief 描述符表物理起点的低 32 位，该起点须按 16 字节对齐。 */
#define REG_QUEUE_DESC_LOW 0x080u
/** @brief 描述符表物理起点的高 32 位，和前一个寄存器给出同一地址。 */
#define REG_QUEUE_DESC_HIGH 0x084u
/** @brief 可用环物理起点的低 32 位，指向由驱动写入的标志字段。 */
#define REG_QUEUE_AVAIL_LOW 0x090u
/** @brief 可用环物理起点的高 32 位，该环通过链首编号发布请求。 */
#define REG_QUEUE_AVAIL_HIGH 0x094u
/** @brief 已用环物理起点的低 32 位，指向由设备更新的标志字段。 */
#define REG_QUEUE_USED_LOW 0x0a0u
/** @brief 已用环物理起点的高 32 位，驱动从该环读取设备的完成进度。 */
#define REG_QUEUE_USED_HIGH 0x0a4u
/** @brief 设备状态字。写零请求复位，协商期间依次置位，保留此前已确认的状态。 */
#define REG_STATUS 0x070u

/** @brief Virtio 状态寄存器的第 0 位表明驱动识别了设备。 */
#define STATUS_ACKNOWLEDGE 1u
/** @brief Virtio 状态寄存器的第 1 位表示驱动可以处理此类设备。 */
#define STATUS_DRIVER 2u
/** @brief Virtio 状态寄存器的第 2 位表示队列准备完毕，驱动可工作。 */
#define STATUS_DRIVER_OK 4u
/** @brief Virtio 状态寄存器的第 3 位用于确认双方接受所选特性。 */
#define STATUS_FEATURES_OK 8u

/** @brief 本实现每次提交只需两个描述符，分别让设备读请求、写响应。 */
#define QUEUE_SIZE 2u
/** @brief NEXT 位在第 0 位，表示描述符链还含下一项。 */
#define DESC_F_NEXT 1u
/** @brief WRITE 位在第 1 位，允许设备写入本项缓冲。 */
#define DESC_F_WRITE 2u
/** @brief 使用一个 4 KiB 页承载本次请求和响应。 */
#define COMMAND_BYTES 4096u
/** @brief 页中点作为响应区起点，防止响应写入请求区域。 */
#define COMMAND_RESPONSE_OFFSET 2048u
/** @brief 本实现给复位状态观察留出的最大轮询次数，单位是轮次。 */
#define POLL_LIMIT 2000000u

#ifdef OSLAB_VGPU_DEBUG
/** @brief 最近发布的控制命令类型，用于调试观察。 */
volatile uint64_t oslab_vgpu_debug_command;
/** @brief 最近完成的响应类型，发布新命令时清零。 */
volatile uint64_t oslab_vgpu_debug_response;
/** @brief 最近收到完成时设备已发布的 used 序号。 */
volatile uint64_t oslab_vgpu_debug_used_index;
#endif

/** @brief 分离环的单个描述符，地址与长度限定设备可访问字节区间。 */
struct vgpu_desc {
    /** @brief 设备访问缓冲时使用的物理地址。 */
    uint64_t address;
    /** @brief 描述符允许访问的字节数。 */
    uint32_t length;
    /** @brief 链式连接及设备可写等属性位。 */
    uint16_t flags;
    /** @brief 只有 NEXT 置位时才解释的下一描述符下标。 */
    uint16_t next;
};

/** @brief 设备写出的完成记录，标识已使用的描述符链。 */
struct vgpu_used_elem {
    /** @brief 设备返回的已完成描述符链的头编号。 */
    uint32_t id;
    /** @brief 设备实际写入的字节数。 */
    uint32_t length;
};

/* 分离环将一条请求分成三部分。描述符指出设备能访问哪些字节，
 * 驱动在可用环（available）中发布请求，设备在已用环（used）中报告完成。 */
/** @brief 一个队列的描述符、共享收发环以及驱动本地游标。 */
struct oslab_vgpu_queue {
    /** @brief 两个描述符重复使用。下标 0 指向请求并串到下标 1，后者指向响应。 */
    struct vgpu_desc descriptors[QUEUE_SIZE];
    /** @brief 可用环头部，由驱动填写通知标志，本实现初始化为零。 */
    volatile uint16_t available_flags;
    /** @brief 驱动发布给设备的累积序号，按 16 位自然回绕，更新它即交出请求。 */
    volatile uint16_t available_index;
    /** @brief 每一格存放一个描述符链首编号。槽位取序号对队列长度的余数。 */
    volatile uint16_t available_ring[QUEUE_SIZE];
    /** @brief 已用环头部，由设备填写通知标志。 */
    volatile uint16_t used_flags;
    /** @brief 设备发布的 16 位完成序号，与 last_used 不同时说明有新完成记录。 */
    volatile uint16_t used_index;
    /** @brief 设备完成后记录链首编号和写入字节数。本路径只等待一条链，用序号判断进度。 */
    volatile struct vgpu_used_elem used_ring[QUEUE_SIZE];
    /** @brief 驱动本地发布计数。先据此选槽，再递增并写回 available_index。 */
    uint16_t next_available;
    /** @brief 驱动已经处理过的完成序号。取走本次结果后递增一，允许 16 位回绕。 */
    uint16_t last_used;
};

/** @brief 取得 gpu 命令租约的 CPU 字节视图，用于复制请求与读取响应。
 * @param gpu 已经取得命令页租约的会话。命令页归还后不能再使用该指针。
 * @return 当前命令租约的可读写 CPU 起点。
 */
static volatile uint8_t *command_bytes(struct oslab_vgpu *gpu)
{
    /* CPU 逐字节填写命令。交给设备的物理地址另写入队列描述符。 */
    return (volatile uint8_t *)gpu->command_lease.cpu;
}

/** @brief 从 source 的字节偏移 offset 读取小端 32 位字段。
 * @param source 设备完成后可读取的命令页或响应区基址。偏移处须有四个可读字节。
 * @param offset 相对基址的字节偏移。
 * @return 按小端解码的无符号 32 位值。
 */
static uint32_t get_u32(const volatile uint8_t *source, size_t offset)
{
    /* 四个字节分别占结果的位 0 至 7、8 至 15、16 至 23 和 24 至 31。 */
    return (uint32_t)source[offset] | ((uint32_t)source[offset + 1] << 8) |
           ((uint32_t)source[offset + 2] << 16) | ((uint32_t)source[offset + 3] << 24);
}

/** @brief 将 destination 起的 count 字节清零，index 是相对起点的字节偏移。
 * @param destination 由 CPU 持有且可写的共享区起点，设备不能同时访问这段内存。
 * @param count 本次处理的字节数量。
 */
static void zero_bytes(volatile uint8_t *destination, size_t count)
{
    /* 用 volatile 逐字节写入共享页，不能假设旧请求或旧响应留下的是零。 */
    for (size_t index = 0; index < count; ++index) {
        destination[index] = 0;
    }
}

/** @brief 在有界轮询内等待 offset 寄存器等于 expected。
 * @param gpu 持有有效寄存器窗口的会话，等待期间通过其 DMA 回调短暂停顿。
 * @param offset 目标寄存器相对窗口起点的字节偏移，必须是 4 的倍数。
 * @param expected 期待读回的完整寄存器值。
 * @return 在轮询上限内观察到 expected 时返回真。
 */
static bool wait_u32(struct oslab_vgpu *gpu, size_t offset, uint32_t expected)
{
    /* count 只限制状态读取轮次，轮询间调用 HAL 的等待提示。 */
    for (size_t count = 0; count < POLL_LIMIT; ++count) {
        if (gpu->registers[offset / 4] == expected) {
            return true;
        }
        gpu->dma.yield(gpu->dma_context);
    }
    return false;
}

/**
 * @brief 等待复位，核实设备状态和两条队列的就绪位全部清零。
 * @param gpu 保留寄存器映射和轮询回调的会话。即使初始化只完成一部分也要检查。
 * @return 三项均在规定的轮询次数内归零才返回 true。超时返回 false，不能释放设备可能访问的内存。
 */
static bool reset_complete(struct oslab_vgpu *gpu)
{
    if (!wait_u32(gpu, REG_STATUS, 0))
        return false;
    /* 选择队列与读取 QueueReady 共用一个寄存器窗口。屏障保证先选中再查询。 */
    for (uint32_t i = 0; i < 2; ++i) {
        gpu->registers[REG_QUEUE_SEL / 4] = i;
        __asm__ volatile("fence iorw, iorw" ::: "memory");
        if (!wait_u32(gpu, REG_QUEUE_READY, 0))
            return false;
    }
    return true;
}

/** @brief 设备停止使用后解除 lease 的固定并释放，成功清空句柄。
 * @param gpu 提供与原分配相同的回调表和内核上下文。
 * @param lease 已经结束设备访问的租约。owner 为空表示没有分配。
 * @param pinned 该租约的借用标记，解除成功后清零，避免重复解除。
 * @return 原来为空或成功归还时为真。
 */
static bool reclaim_lease(struct oslab_vgpu *gpu, struct oslab_vgpu_lease *lease, bool *pinned)
{
    /* owner 为空表示没有待归还的分配。 */
    if (lease->owner == NULL) {
        return true;
    }
    /* pinned 记录是否还需配对 unpin。release 失败保留句柄供上层识别。 */
    if (*pinned) {
        gpu->dma.unpin(gpu->dma_context, lease);
        *pinned = false;
    }
    if (!gpu->dma.release(gpu->dma_context, lease))
        return false;
    *lease = (struct oslab_vgpu_lease){0};
    return true;
}

/* 只有复位确认后才回收设备持有的队列、命令和帧租约；逐项失败保留
 * failed 状态，全部回收成功后才把实例清零以允许重新初始化。 */
/** @brief 复位后依次归还候选帧、当前帧、命令与两个队列所占资源。
 * @param gpu 已确认复位的实例。只要有一份租约未归还就保留实例并标为失败。
 * @return 所有仍持有的租约均已归还时为真。
 */
static bool reclaim_after_reset(struct oslab_vgpu *gpu)
{
    /* reclaimed 汇总所有回收结果，单个失败也应继续尝试归还其余租约。 */
    bool reclaimed = true;
    if (!reclaim_lease(gpu, &gpu->pending_lease, &gpu->pending_pinned)) {
        reclaimed = false;
    }
    if (!reclaim_lease(gpu, &gpu->frame_lease, &gpu->frame_pinned)) {
        reclaimed = false;
    }
    if (!reclaim_lease(gpu, &gpu->command_lease, &gpu->command_pinned)) {
        reclaimed = false;
    }
    if (!reclaim_lease(gpu, &gpu->control_queue_lease, &gpu->control_queue_pinned)) {
        reclaimed = false;
    }
    if (!reclaim_lease(gpu, &gpu->cursor_queue_lease, &gpu->cursor_queue_pinned)) {
        reclaimed = false;
    }
    /* 任一失败就保留实例，不把尚在跟踪的分配覆盖掉。 */
    if (!reclaimed) {
        gpu->failed = true;
        return false;
    }
    /* state 是实例的可写字节视图，index 遍历清零使其可以再次初始化。 */
    volatile uint8_t *state = (volatile uint8_t *)gpu;
    for (size_t index = 0; index < sizeof(*gpu); ++index) {
        state[index] = 0;
    }
    return true;
}

/** @brief 在初始化失败后先令设备复位，再清理本次已取得的租约。
 * @param gpu 协商尚未完成的实例，必须保留已取得的租约和寄存器地址供清理。
 * @return 始终返回假，标记调用者的本次初始化未完成。
 */
static bool abort_initialization(struct oslab_vgpu *gpu)
{
    gpu->registers[REG_STATUS / 4] = 0;
    /* 无法确认复位时仍可能发生 DMA，保留实例等上层处理。 */
    if (!reset_complete(gpu)) {
        gpu->failed = true;
        return false;
    }
    (void)reclaim_after_reset(gpu);
    return false;
}

/** @brief 用一个基础页的对齐申请 bytes 字节，验证返回 lease 的 CPU 视图和大小。
 * @param gpu 提供内核 DMA 分配回调和对应的上下文。
 * @param bytes 需要的正字节数，队列和命令各一页，帧按实际输出尺寸计算。
 * @param lease 用于接收新分配的空租约，成功后仍需 pin 才能交给设备。
 * @return 分配成功且 CPU 视图可容纳所需字节时为真。
 */
static bool allocate_lease(struct oslab_vgpu *gpu, size_t bytes, struct oslab_vgpu_lease *lease)
{
    /* HAL 负责取得物理页。驱动还须检查 CPU 访问这些页的地址和可用长度。 */
    return gpu->dma.allocate(gpu->dma_context, bytes, 4096, lease) && lease->cpu != NULL &&
           lease->bytes >= bytes;
}

/* 分配并固定队列页，通过 HAL 获取各区间 GPA，再写入 MMIO。
 * QueueReady 确认前不认为队列已建立；不把 CPU 虚拟指针直接交给设备。 */
/** @brief 选择 index 指定的队列，固定队列租约并将队列指针与固定状态交给调用者。
 * @param gpu 完成特性协商、尚未向设备写入 DRIVER_OK 的实例。
 * @param index 选 0 配置控制队列，选 1 配置光标队列。
 * @param lease 保存本队列所用页的租约，失败时由初始化的撤销路径负责回收。
 * @param out_queue 成功时接收所配置队列的 CPU 视图。
 * @param out_pinned 初值为 false。固定成功就置位，即使后来配置失败也让清理代码知道须解除借用。
 * @return 设备接受该队列的地址、布局和大小后为真。
 */
static bool configure_queue(struct oslab_vgpu *gpu, uint32_t index, struct oslab_vgpu_lease *lease,
                            struct oslab_vgpu_queue **out_queue, bool *out_pinned)
{
    /* regs 是 MMIO 的 32 位视图。一张 4 KiB 页容纳本实现整套队列。 */
    volatile uint32_t *regs = gpu->registers;
    if (!allocate_lease(gpu, 4096, lease)) {
        return false;
    }
    /* 固定失败就不会发布设备地址。成功必须记入 out_pinned 供失败清理。 */
    if (!gpu->dma.pin(gpu->dma_context, lease)) {
        return false;
    }
    *out_pinned = true;
    zero_bytes((volatile uint8_t *)lease->cpu, 4096);
    /* queue 是 CPU 视图。目标队列放不下两个描述符时无法收发请求。 */
    struct oslab_vgpu_queue *queue = (struct oslab_vgpu_queue *)lease->cpu;
    regs[REG_QUEUE_SEL / 4] = index;
    if (regs[REG_QUEUE_NUM_MAX / 4] < QUEUE_SIZE) {
        return false;
    }
    /* 三个 GPA 分别指向描述符表、可用环和已用环。HAL 要单独确认每段范围。 */
    uint64_t descriptor_gpa = 0;
    uint64_t available_gpa = 0;
    uint64_t used_gpa = 0;
    if (!gpu->dma.gpa(gpu->dma_context, lease, 0, sizeof(queue->descriptors), &descriptor_gpa) ||
        !gpu->dma.gpa(gpu->dma_context, lease, offsetof(struct oslab_vgpu_queue, available_flags),
                      offsetof(struct oslab_vgpu_queue, used_flags) -
                          offsetof(struct oslab_vgpu_queue, available_flags),
                      &available_gpa) ||
        !gpu->dma.gpa(gpu->dma_context, lease, offsetof(struct oslab_vgpu_queue, used_flags),
                      4 + QUEUE_SIZE * sizeof(struct vgpu_used_elem), &used_gpa)) {
        return false;
    }
    /* 分离环要求上述三部分分别按 16、2、4 字节对齐。 */
    if ((descriptor_gpa & 15u) != 0 || (available_gpa & 1u) != 0 || (used_gpa & 3u) != 0) {
        return false;
    }
    /* MMIO 地址寄存器各宽 32 位，分两次写入 64 位 GPA。 */
    regs[REG_QUEUE_NUM / 4] = QUEUE_SIZE;
    regs[REG_QUEUE_DESC_LOW / 4] = (uint32_t)descriptor_gpa;
    regs[REG_QUEUE_DESC_HIGH / 4] = (uint32_t)(descriptor_gpa >> 32);
    regs[REG_QUEUE_AVAIL_LOW / 4] = (uint32_t)available_gpa;
    regs[REG_QUEUE_AVAIL_HIGH / 4] = (uint32_t)(available_gpa >> 32);
    regs[REG_QUEUE_USED_LOW / 4] = (uint32_t)used_gpa;
    regs[REG_QUEUE_USED_HIGH / 4] = (uint32_t)(used_gpa >> 32);
    regs[REG_QUEUE_READY / 4] = 1;
    /* 设备未确认 Ready 时不发布 out_queue。 */
    if (regs[REG_QUEUE_READY / 4] != 1) {
        return false;
    }
    *out_queue = queue;
    return true;
}

/* 命令与响应用两个链式描述符：设备读请求、写响应。先固定命令租约，
 * 发布 available 后通知设备，等 used 更新并检查响应/fence，最后解除固定。
 * 内存屏障保证内容先于索引发布，读取响应晚于观察到完成。 */
/** @brief 复制 request 并用两个描述符收发，匹配响应类型及可选 fence 后返回。
 * @param gpu 持有命令页和当前完成编号的会话，一次只允许一条在途请求。
 * @param queue 已配置且可用的分离环队列，二维控制命令走队列 0。
 * @param request 以控制头开头的内核请求，在函数复制完成之前必须保持可读。
 * @param request_size 请求总字节数，非零且不得超出命令页前半部。
 * @param response_size 从命令页中点起预留给响应的字节数，至少 24，最大 1024。
 * @param expected_response 本命令认可的成功响应类型。
 * @param fence 为真时要求回显编号并确认命令执行完毕。
 * @return 设备响应类型符合预期，且启用的 fence 检查通过时为真。
 */
static bool submit(struct oslab_vgpu *gpu, struct oslab_vgpu_queue *queue, const void *request,
                   size_t request_size, size_t response_size, uint32_t expected_response,
                   bool fence)
{
    /* 请求不能覆盖半页之后的响应区，响应需容纳协议头且不超过本实现的 1024 字节上限。 */
    if (gpu->failed || request_size > COMMAND_RESPONSE_OFFSET || response_size > 1024 ||
        request_size == 0 || response_size < sizeof(struct virtio_gpu_ctrl_hdr)) {
        return false;
    }
    /* 固定失败表示不能把命令页交给设备。 */
    if (!gpu->dma.pin(gpu->dma_context, &gpu->command_lease)) {
        return false;
    }
    gpu->command_pinned = true;
    /* buffer 为共享页 CPU 视图，source 是调用者请求，index 按字节复制。 */
    volatile uint8_t *buffer = command_bytes(gpu);
    zero_bytes(buffer, COMMAND_BYTES);
    const uint8_t *source = request;
    for (size_t index = 0; index < request_size; ++index) {
        buffer[index] = source[index];
    }
    /* 需要等待命令执行完毕时让设备回显本次标识，hdr 是请求头。 */
    if (fence) {
        volatile struct virtio_gpu_ctrl_hdr *hdr = (volatile void *)buffer;
        hdr->flags = VIRTIO_GPU_FLAG_FENCE;
        hdr->fence_id = gpu->next_fence;
    }
#ifdef OSLAB_VGPU_DEBUG
    oslab_vgpu_debug_command = get_u32(buffer, 0);
    oslab_vgpu_debug_response = 0;
#endif
    /* request_gpa、response_gpa 是两个缓冲段的设备地址。翻译失败时归还本次固定。 */
    uint64_t request_gpa = 0;
    uint64_t response_gpa = 0;
    if (!gpu->dma.gpa(gpu->dma_context, &gpu->command_lease, 0, request_size, &request_gpa) ||
        !gpu->dma.gpa(gpu->dma_context, &gpu->command_lease, COMMAND_RESPONSE_OFFSET, response_size,
                      &response_gpa)) {
        gpu->dma.unpin(gpu->dma_context, &gpu->command_lease);
        gpu->command_pinned = false;
        return false;
    }
    /* 只允许设备写第二个描述符。第一个描述符中的 NEXT 将请求和响应连成一条链。 */
    queue->descriptors[0] = (struct vgpu_desc){request_gpa, (uint32_t)request_size, DESC_F_NEXT, 1};
    queue->descriptors[1] =
        (struct vgpu_desc){response_gpa, (uint32_t)response_size, DESC_F_WRITE, 0};
    /* head 是可用环槽，写入的 0 是请求链首个描述符的编号。 */
    uint16_t head = queue->next_available % QUEUE_SIZE;
    queue->available_ring[head] = 0;
    /* 先写好描述符和环槽，再推进共享序号。否则设备可能按旧地址读写。 */
    __asm__ volatile("fence rw, w" ::: "memory");
    ++queue->next_available;
    queue->available_index = queue->next_available;
    __asm__ volatile("fence rw, rw" ::: "memory");
    /* 控制命令走队列 0，光标命令走队列 1。 */
    gpu->registers[REG_QUEUE_SEL / 4] = queue == gpu->control_queue ? 0u : 1u;
    gpu->registers[REG_QUEUE_NOTIFY / 4] = queue == gpu->control_queue ? 0u : 1u;
    /* 设备异步处理请求。仅凭轮询次数无法判断命令失败，故在设备更新已用环之前
     * 始终保持 DMA 固定。若设备一直不响应，最终会触及宿主运行期限。 */
    while (queue->used_index == queue->last_used) {
        gpu->dma.yield(gpu->dma_context);
    }
    /* 看到完成序号变化后才读取共享响应。本实现一次只提交一条链，前进一个序号即可。 */
    __asm__ volatile("fence r, rw" ::: "memory");
    ++queue->last_used;
    /* response 指向 DMA 页的响应半区。偏移 0、4、8 分别存类型、标志、64 位 fence。 */
    const volatile uint8_t *response = buffer + COMMAND_RESPONSE_OFFSET;
    uint32_t response_type = get_u32(response, 0);
    uint32_t response_flags = get_u32(response, 4);
    uint64_t response_fence =
        (uint64_t)get_u32(response, 8) | ((uint64_t)get_u32(response, 12) << 32);
    /* valid 先核对命令预期的响应类型，如有 fence 再核对标志和编号。 */
    bool valid = response_type == expected_response;
#ifdef OSLAB_VGPU_DEBUG
    oslab_vgpu_debug_response = response_type;
    oslab_vgpu_debug_used_index = queue->used_index;
#endif
    if (fence) {
        valid = valid && (response_flags & VIRTIO_GPU_FLAG_FENCE) != 0 &&
                response_fence == gpu->next_fence;
        ++gpu->next_fence;
    }
    /* 已用环已经交回描述符，协议响应即使不符合预期也要结束对命令页的借用。 */
    gpu->dma.unpin(gpu->dma_context, &gpu->command_lease);
    gpu->command_pinned = false;
    return valid;
}

/* 下列2D命令构造移植自RT-Thread的同名函数，去掉RT设备/类型依赖。
 * 请求先复制到真实DMA命令页；所有响应按fence确认后才返回调用处。 */
/** @brief 向控制队列发送 bytes 字节请求，等待带正确 fence 的无载荷成功响应。
 * @param gpu 控制队列和命令页均已就绪的独占会话。
 * @param request 以二维命令头开头的请求，提交时补上 fence 标志和编号。
 * @param bytes 整条请求的字节数，包含可能紧跟命令头的内存描述。
 * @return 收到带本次 fence 的无载荷成功响应时为真。
 */
static bool virtio_gpu_ctrl_send_command(struct oslab_vgpu *gpu, const void *request, size_t bytes)
{
    /* 设备只返回响应头。最后一个参数要求完成编号与本次请求匹配。 */
    return submit(gpu, gpu->control_queue, request, bytes, sizeof(struct virtio_gpu_ctrl_hdr),
                  VIRTIO_GPU_RESP_OK_NODATA, true);
}

/** @brief 用 resource_id 在设备端创建 width 乘 height 的 BGRA 二维资源。
 * @param gpu 持有控制队列的会话。创建成功后需再为图像绑定像素存储。
 * @param resource_id 尚未被使用的非零资源号，换尺寸时须与旧图像不同。
 * @param width 设备实际资源宽度，单位为像素，含右侧补列。
 * @param height 设备实际资源高度，单位为行，含底部补行。
 * @return 设备成功建立该资源时为真。
 */
static bool virtio_gpu_create_2d_resource(struct oslab_vgpu *gpu, uint32_t resource_id,
                                          uint32_t width, uint32_t height)
{
    /* 保留位和本次不用的三维上下文从零开始，像素格式与调用者提供的 BGRA 顺序一致。 */
    struct virtio_gpu_resource_create_2d req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_CREATE_2D;
    req.resource_id = resource_id;
    req.format = VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM;
    req.width = width;
    req.height = height;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 提交解除 resource_id 引用的命令，等待设备确认。
 * @param gpu 已切换到新图像或正在结束显示的会话。
 * @param resource_id 要由设备释放的旧资源号，此时已经解除像素存储的绑定。
 * @return 设备确认解除资源引用时为真。
 */
static bool virtio_gpu_unref_resource(struct oslab_vgpu *gpu, uint32_t resource_id)
{
    /* 这一步释放设备端图像编号。像素页属于客体内核，另由 reclaim_lease 归还。 */
    struct virtio_gpu_resource_unref req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_UNREF;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 通过一个连续的 DMA 区间，把 lease 的前 size 字节绑定到 resource_id。
 * @param gpu 将使用其 DMA 回调取得设备地址，并通过控制队列发送请求。
 * @param resource_id 已创建、尚未绑定像素内存的设备端资源编号。
 * @param lease 已固定且物理地址连续的像素页租约，设备可能访问时必须保持有效。
 * @param size 补齐后的帧字节数，必须落在租约内，且能用协议的 32 位长度表示。
 * @return 地址翻译有效且设备确认绑定时为真。
 */
static bool virtio_gpu_attach_backing_resource(struct oslab_vgpu *gpu, uint32_t resource_id,
                                               const struct oslab_vgpu_lease *lease, size_t size)
{
    /** @brief 绑定请求和紧随其后的一条内存描述放在同一块连续区域，作为一条命令提交。 */
    struct {
        struct virtio_gpu_resource_attach_backing req;  /**< 给出资源编号和后续条目数。 */
        struct virtio_gpu_mem_entry mem;  /**< 一段连续页的设备物理起点和可读字节数。 */
    } req = {0};  /**< 整条命令先清零，包括协议保留的填充位。 */
    /* address 是经 HAL 校验后交给设备的物理起点，mem 描述这一段 backing。 */
    uint64_t address;
    /* 上游的rt_kmem_v2p在这里改由正常HAL验证并转换整段DMA地址。 */
    if (!gpu->dma.gpa(gpu->dma_context, lease, 0, size, &address))
        return false;
    req.req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING;
    req.req.resource_id = resource_id;
    /* 本实现持有一段连续内存，协议条目数因此为 1。 */
    req.req.nr_entries = 1;
    req.mem.addr = address;
    req.mem.length = (uint32_t)size;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 通知设备解除图像与后备内存的关联，等待成功响应。
 * @param gpu 管理图像和对应像素页的会话，解除成功前不能归还像素页。
 * @param resource_id 已经停止在输出上显示的旧图像编号。
 * @return 设备确认分离且回显本次完成编号时返回 true，失败时须保留租约。
 */
static bool virtio_gpu_detach_backing_resource(struct oslab_vgpu *gpu, uint32_t resource_id)
{
    /* 只告诉设备解除与后备存储的关联。得到确认后才可以继续释放旧资源和物理页。 */
    struct virtio_gpu_resource_detach_backing req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_DETACH_BACKING;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 令固定输出 0 扫描 resource_id 中从原点起的 width 乘 height 像素。
 * @param gpu 已经接管输出 0 的控制会话。
 * @param resource_id 新画面的资源编号，传 0 表示关闭输出。
 * @param width 从原点开始显示的像素列数，关闭时传 0。
 * @param height 从原点开始显示的像素行数，关闭时传 0。
 * @return 设备确认目标输出的设置时为真。
 */
static bool virtio_gpu_set_scanout(struct oslab_vgpu *gpu, uint32_t resource_id, uint32_t width,
                                   uint32_t height)
{
    /* 清零后矩形原点保持 (0, 0)。关闭时三个参数都为 0，表示禁用输出 0。 */
    struct virtio_gpu_set_scanout req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_SET_SCANOUT;
    req.r.width = width;
    req.r.height = height;
    req.scanout_id = 0;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 刷新 resource_id 的整帧区域，使已上传像素可见。
 * @param gpu 已完成本次像素上传并选好输出的会话。
 * @param resource_id 当前要显示的图像编号。
 * @param width 刷新矩形的像素列数，包含补齐的列。
 * @param height 刷新矩形的像素行数，包含补齐的行。
 * @return 设备确认完成矩形刷新时为真。
 */
static bool virtio_gpu_flush_resource(struct oslab_vgpu *gpu, uint32_t resource_id, uint32_t width,
                                      uint32_t height)
{
    /* 像素已由上传命令复制到宿主资源。这里再通知设备哪些区域需要刷新。 */
    struct virtio_gpu_resource_flush req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_FLUSH;
    req.r.width = width;
    req.r.height = height;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 从已绑定内存的起点上传整帧，把像素复制到宿主的二维资源。
 * @param gpu 持有已填好像素且已固定的帧租约的会话。
 * @param resource_id 已经绑定这份后备内存的宿主图像编号。
 * @param width 上传矩形的像素列数，与设备端资源行宽相同。
 * @param height 上传的像素行数，包含补齐的行。
 * @return 设备确认像素已上传时为真。
 */
static bool virtio_gpu_transfer_to_host_2d(struct oslab_vgpu *gpu, uint32_t resource_id,
                                           uint32_t width, uint32_t height)
{
    /* 本次上传从后备内存第一个像素开始，矩形覆盖补齐后的整个资源。 */
    struct virtio_gpu_transfer_to_host_2d req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D;
    req.r.width = width;
    req.r.height = height;
    req.offset = 0;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/**
 * @brief 在空会话上协商现代 Virtio 特性并建立控制队列和光标队列。
 * @param gpu 独占的驱动状态，第一次调用前清零。尚未完成关闭的会话不能重新初始化。
 * @param registers 整页已映射的 GPU 寄存器窗口，按 32 位访问。
 * @param dma 用来申请、固定、翻译和归还设备内存的回调表，本函数复制表内函数指针。
 * @param context 与回调表配套的内核上下文，必须一直保留到设备停用并完成回收。
 * @return 两条队列都就绪才返回 true。失败返回 false。若已接管设备，先尝试复位，无法确认时保留租约。
 */
bool oslab_vgpu_init(struct oslab_vgpu *gpu, volatile uint32_t *registers,
                     const struct oslab_vgpu_dma_ops *dma, void *context)
{
    /* 所有回调均须可用。魔数按小端拼成 virt，版本 2 表示现代 MMIO，设备号 16 表示 GPU。 */
    if (gpu == NULL || registers == NULL || dma == NULL || dma->allocate == NULL ||
        dma->pin == NULL || dma->unpin == NULL || dma->gpa == NULL || dma->release == NULL ||
        dma->yield == NULL || registers[REG_MAGIC / 4] != 0x74726976u ||
        registers[REG_VERSION / 4] != 2u || registers[REG_DEVICE_ID / 4] != 16u) {
        return false;
    }
    /* 实例仍绑定寄存器或处在活动、失败状态时不能覆盖已有租约。 */
    if (gpu->registers != NULL || gpu->failed || gpu->initialized) {
        return false;
    }
    /* state 和 index 用于逐字节初始化通过空闲检查的实例。 */
    volatile uint8_t *state = (volatile uint8_t *)gpu;
    for (size_t index = 0; index < sizeof(*gpu); ++index) {
        state[index] = 0;
    }
    gpu->registers = registers;
    gpu->dma = *dma;
    gpu->dma_context = context;
    /* fence 编号从 1 开始。写 Status=0 请求复位，观察归零才可协商。 */
    gpu->next_fence = 1;
    registers[REG_STATUS / 4] = 0;
    if (!reset_complete(gpu)) {
        return abort_initialization(gpu);
    }
    /* 先告诉设备驱动已识别它并准备接管，随后才选择双方共同支持的特性。 */
    registers[REG_STATUS / 4] = STATUS_ACKNOWLEDGE;
    registers[REG_STATUS / 4] |= STATUS_DRIVER;
    /* features_high 为特性字 1，其第 0 位是全局第 32 位 VERSION_1。 */
    registers[REG_DEVICE_FEATURES_SEL / 4] = 1;
    uint32_t features_high = registers[REG_DEVICE_FEATURES / 4];
    if ((features_high & 1u) == 0) {
        return abort_initialization(gpu);
    }
    /* 只协商 VERSION_1。先清低 32 位，再把高 32 位的第 0 位置一。 */
    registers[REG_DRIVER_FEATURES_SEL / 4] = 0;
    registers[REG_DRIVER_FEATURES / 4] = 0;
    registers[REG_DRIVER_FEATURES_SEL / 4] = 1;
    registers[REG_DRIVER_FEATURES / 4] = 1;
    /* 设备可清除 FEATURES_OK 拒绝所写特性，此时进入复位清理。 */
    registers[REG_STATUS / 4] |= STATUS_FEATURES_OK;
    if ((registers[REG_STATUS / 4] & STATUS_FEATURES_OK) == 0) {
        return abort_initialization(gpu);
    }
    /* 任一命令页或队列准备失败均回到同一清理路径。 */
    if (!allocate_lease(gpu, COMMAND_BYTES, &gpu->command_lease)) {
        return abort_initialization(gpu);
    }
    if (!configure_queue(gpu, 0, &gpu->control_queue_lease, &gpu->control_queue,
                         &gpu->control_queue_pinned) ||
        !configure_queue(gpu, 1, &gpu->cursor_queue_lease, &gpu->cursor_queue,
                         &gpu->cursor_queue_pinned)) {
        return abort_initialization(gpu);
    }
    /* 两条队列都已核对 Ready 才向设备宣布 DRIVER_OK，并允许上层提交画面。 */
    gpu->queues_ready = true;
    registers[REG_STATUS / 4] |= STATUS_DRIVER_OK;
    gpu->initialized = true;
    return true;
}

/**
 * @brief 为固定 QEMU 选择实际扫描输出的宽或高。
 * @param logical 调用者给出的一个方向上的正像素数。
 * @return 至少取 16。扩展只针对设备侧存储，不能因此多读调用者的像素。
 */
static uint32_t scanout_size(uint32_t logical)
{
    /* 分别对宽、高取下限。例如 8 × 24 的图像在设备侧占 16 × 24。 */
    return logical < 16u ? 16u : logical;
}

/**
 * @brief 把紧排图像写到当前或候选帧的 DMA 页，补齐边缘后重新固定。
 * @param gpu 上一次传输已经完成的会话。
 * @param lease 容量足以容纳补齐后的整帧，且 CPU 映射有效的租约。
 * @param pinned 该租约是否仍处于设备借用中，结束旧借用和开始新借用时都要更新。
 * @param source 调用期间可读的原始 BGRA 像素，行与行之间无填充。
 * @param width 已验证的原图宽度，按像素计，至少为 1。
 * @param height 已验证的原图高度，按行计，至少为 1。
 * @return 复制并重新固定成功返回 true。固定失败返回 false，此时像素已写入但不能发起传输。
 */
static bool copy_frame(struct oslab_vgpu *gpu, struct oslab_vgpu_lease *lease, bool *pinned,
                       const uint8_t *source, uint32_t width, uint32_t height)
{
    /* 上一次传输已经完成。CPU 重新填图期间，旧画面仍由设备侧资源显示。 */
    if (*pinned) {
        gpu->dma.unpin(gpu->dma_context, lease);
        *pinned = false;
    }
    uint8_t *pixels = lease->cpu;
    /* 一行源数据只有 row_bytes 字节。目标行距 stride 可能更大，两者不能混用。 */
    size_t row_bytes = (size_t)width * 4u;
    size_t stride = (size_t)scanout_size(width) * 4u;
    size_t rows = scanout_size(height);
    for (size_t y = 0; y < rows; ++y) {
        size_t source_y = y < height ? y : height - 1u;
        const uint8_t *row = source + source_y * row_bytes;
        uint8_t *dest = pixels + y * stride;
        for (size_t x = 0; x < row_bytes; ++x)
            dest[x] = row[x];
        /* 右边缺列就重复最后一个像素。下边缺行时，source_y 已选中最后一行。 */
        for (size_t x = row_bytes; x < stride; ++x)
            dest[x] = dest[x - 4u];
    }
    /* 整幅图填完才开始新的设备借用。失败时 pinned 保持为假。 */
    if (!gpu->dma.pin(gpu->dma_context, lease))
        return false;
    *pinned = true;
    return true;
}

/**
 * @brief 同步更新一幅完整画面，依据实际输出尺寸决定是否需要更换设备资源。
 * @param gpu 已初始化且可用的独占会话，失败后须检查 failed 再决定能否重试。
 * @param bgra 内核可读的紧排 BGRA 数据，返回后即可复用原缓冲区。
 * @param byte_len 源数据总字节数，必须等于 width 乘 height 再乘 4。
 * @param width 原图每行 1 到 1280 个像素。
 * @param height 原图 1 到 720 行。
 * @return 设备确认更新并完成资源交接返回 true。参数、分配或设备操作失败返回 false，未安全撤下的租约留待复位。
 */
bool oslab_vgpu_present(struct oslab_vgpu *gpu, const uint8_t *bgra, size_t byte_len,
                        uint32_t width, uint32_t height)
{
    /* 每个像素四字节，先用支持的宽高上界约束乘法，再核实总长度。 */
    if (gpu == NULL || bgra == NULL || !gpu->initialized || gpu->failed || width == 0 ||
        width > OSLAB_VGPU_MAX_WIDTH || height == 0 || height > OSLAB_VGPU_MAX_HEIGHT ||
        byte_len != (size_t)width * (size_t)height * 4u)
        return false;

    /* 保留调用者的逻辑宽高供复制使用。后面的资源分配和设备命令改用补齐后的尺寸。 */
    const uint32_t columns = width, rows = height;
    width = scanout_size(columns);
    height = scanout_size(rows);
    size_t device_bytes = (size_t)width * (size_t)height * 4u;

    /* 尺寸相同可复用当前资源，复制失败就返回，命令失败则标记设备不可继续。 */
    if (gpu->frame_lease.owner != NULL && width == gpu->width && height == gpu->height) {
        if (!copy_frame(gpu, &gpu->frame_lease, &gpu->frame_pinned, bgra, columns, rows))
            return false;
        if (!virtio_gpu_transfer_to_host_2d(gpu, gpu->resource_id, width, height) ||
            !virtio_gpu_flush_resource(gpu, gpu->resource_id, width, height)) {
            gpu->failed = true;
            return false;
        }
        return true;
    }

    /* 首帧或实际尺寸变化时另行准备新图。若分配失败，旧的显示区域、尺寸和像素都不变。 */
    if (!allocate_lease(gpu, device_bytes, &gpu->pending_lease))
        return false;
    /* 候选尚未绑定时可以回收，回收失败要保留失败状态。 */
    if (!copy_frame(gpu, &gpu->pending_lease, &gpu->pending_pinned, bgra, columns, rows)) {
        if (!reclaim_lease(gpu, &gpu->pending_lease, &gpu->pending_pinned))
            gpu->failed = true;
        return false;
    }
    /* 设备资源号 1 和 2 交替使用，更新时允许新旧资源同时存在。 */
    uint32_t next_id = gpu->resource_id == 1 ? 2u : 1u;
    if (!virtio_gpu_create_2d_resource(gpu, next_id, width, height) ||
        !virtio_gpu_attach_backing_resource(gpu, next_id, &gpu->pending_lease, device_bytes) ||
        !virtio_gpu_transfer_to_host_2d(gpu, next_id, width, height) ||
        !virtio_gpu_set_scanout(gpu, next_id, width, height) ||
        /* 任一步设备命令未获确认，保留两份租约到复位后再回收。 */
        !virtio_gpu_flush_resource(gpu, next_id, width, height)) {
        gpu->failed = true;
        return false;
    }
    /* 新画面已可见且刷新完成，才归还旧设备资源和DMA页。发生设备错误时
     * 两份租约仍在实例中，shutdown必须先确认复位后才能统一回收。 */
    if (gpu->frame_lease.owner != NULL &&
        (!virtio_gpu_detach_backing_resource(gpu, gpu->resource_id) ||
         !virtio_gpu_unref_resource(gpu, gpu->resource_id) ||
         !reclaim_lease(gpu, &gpu->frame_lease, &gpu->frame_pinned))) {
        gpu->failed = true;
        return false;
    }
    /* fence已完成，先结束候选句柄的借用，再把持有权交给当前帧。
     * HAL可记住pin时的句柄地址，因此不能直接搬走仍在借用的结构。 */
    gpu->dma.unpin(gpu->dma_context, &gpu->pending_lease);
    gpu->pending_pinned = false;
    gpu->frame_lease = gpu->pending_lease;
    gpu->pending_lease = (struct oslab_vgpu_lease){0};
    gpu->resource_id = next_id;
    gpu->width = width;
    gpu->height = height;
    gpu->frame_pinned = gpu->dma.pin(gpu->dma_context, &gpu->frame_lease);
    /* 新持有句柄固定失败，保留可供关闭清理的状态。 */
    if (!gpu->frame_pinned) {
        gpu->failed = true;
        return false;
    }
    return true;
}

/**
 * @brief 停止输出并复位设备，确认设备放弃 DMA 访问后才逐项回收。
 * @param gpu 已初始化的会话，或初始化未成且还保留设备状态的会话。必须独占且映射仍有效。
 * @return 复位和回收都完成时清空实例并返回 true。状态非法、复位超时或回收不完整时返回 false。
 */
bool oslab_vgpu_shutdown(struct oslab_vgpu *gpu)
{
    /* 只有已初始化或需保留失败资源的实例才有关闭工作。 */
    if (gpu == NULL || gpu->registers == NULL || (!gpu->initialized && !gpu->failed))
        return false;
    /* 正常活动资源可先分离。先前已失败时直接通过复位撤销设备访问。 */
    if (gpu->initialized && !gpu->failed && gpu->frame_lease.owner != NULL) {
        /* 只有真正关闭会话时才将scanout置零，正常帧更新不经过黑屏状态。 */
        if (!virtio_gpu_set_scanout(gpu, 0, 0, 0) ||
            !virtio_gpu_detach_backing_resource(gpu, gpu->resource_id) ||
            !virtio_gpu_unref_resource(gpu, gpu->resource_id))
            gpu->failed = true;
    }
    /* 即使正常关闭命令没有成功，只要后面确认复位，仍然可以安全回收。 */
    gpu->registers[REG_STATUS / 4] = 0;
    /* 复位超时保留资源，防止 DMA 在回收之后继续写入。 */
    if (!reset_complete(gpu)) {
        gpu->failed = true;
        return false;
    }
    return reclaim_after_reset(gpu);
}
