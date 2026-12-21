/*
 * Copyright (c) 2006-2023, RT-Thread Development Team
 * SPDX-License-Identifier: Apache-2.0
 * OSLab移植：2D协议布局、命令构造和持久framebuffer更新源自RT-Thread。
 * MMIO队列、DMA HAL和课程接口由本框架接入；上游版本见README/NOTICE。
 */
/* 已提供的 GPU 协议实现，阅读顺序：init 协商并建队列，present 创建
 * 二维资源并绑定 DMA 帧，submit 发命令并等完成，shutdown 复位后回收。
 * 设备寄存器访问和内存屏障在本文件；内存所有权/地址翻译由 HAL 提供。 */
/** @file
 * @brief Virtio-MMIO GPU 队列协商、二维命令及设备帧租约实现。
 */
#include "oslab/virtio_gpu.h"
#include "rtthread_gpu_protocol.h"

#include <limits.h>

/* Virtio-MMIO v2 寄存器字节偏移，访问 uint32_t 寄存器数组时除以 4。 */
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读 MMIO 魔数字段。 */
#define REG_MAGIC 0x000u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读取 MMIO 传输版本。 */
#define REG_VERSION 0x004u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读取 Virtio 设备类型。 */
#define REG_DEVICE_ID 0x008u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读取所选的设备特性字。 */
#define REG_DEVICE_FEATURES 0x010u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于选择读取哪一个 32 位设备特性字。 */
#define REG_DEVICE_FEATURES_SEL 0x014u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于写入所选驱动特性字。 */
#define REG_DRIVER_FEATURES 0x020u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于选择写入哪一个 32 位驱动特性字。 */
#define REG_DRIVER_FEATURES_SEL 0x024u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于选择要配置或查询的队列。 */
#define REG_QUEUE_SEL 0x030u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读取所选队列支持的最大槽数。 */
#define REG_QUEUE_NUM_MAX 0x034u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于设置实际使用的槽数。 */
#define REG_QUEUE_NUM 0x038u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于发布或检查所选队列的就绪状态。 */
#define REG_QUEUE_READY 0x044u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于向指定队列发送通知。 */
#define REG_QUEUE_NOTIFY 0x050u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于描述符表的设备物理地址低 32 位。 */
#define REG_QUEUE_DESC_LOW 0x080u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于描述符表的设备物理地址高 32 位。 */
#define REG_QUEUE_DESC_HIGH 0x084u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于可用环的设备物理地址低 32 位。 */
#define REG_QUEUE_AVAIL_LOW 0x090u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于可用环的设备物理地址高 32 位。 */
#define REG_QUEUE_AVAIL_HIGH 0x094u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于已用环的设备物理地址低 32 位。 */
#define REG_QUEUE_USED_LOW 0x0a0u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于已用环的设备物理地址高 32 位。 */
#define REG_QUEUE_USED_HIGH 0x0a4u
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读写设备协商及复位状态。 */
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

/* split virtqueue：描述符指出设备可访问的 GPA，available 发布请求，
 * used 回报完成；next_available/last_used 是驱动侧消费进度。 */
/** @brief 一个队列的描述符、共享收发环以及驱动本地游标。 */
struct oslab_vgpu_queue {
    /** @brief 环中各 DMA 缓冲的描述符表。 */
    struct vgpu_desc descriptors[QUEUE_SIZE];
    /** @brief 驱动控制的通知标志。 */
    volatile uint16_t available_flags;
    /** @brief 驱动已发布的累积 16 位序号。 */
    volatile uint16_t available_index;
    /** @brief 向设备交付描述符链头编号的环。 */
    volatile uint16_t available_ring[QUEUE_SIZE];
    /** @brief 由设备填写的已用环通知标志。 */
    volatile uint16_t used_flags;
    /** @brief 设备已发布的累积完成序号。 */
    volatile uint16_t used_index;
    /** @brief 设备写入描述符编号与写入长度的环。 */
    volatile struct vgpu_used_elem used_ring[QUEUE_SIZE];
    /** @brief 驱动本地记录的下一次发布序号。 */
    uint16_t next_available;
    /** @brief 驱动本地已消费到的完成序号。 */
    uint16_t last_used;
};

/** @brief 取得 gpu 命令租约的 CPU 字节视图，用于复制请求与读取响应。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @return 当前命令租约的可读写 CPU 起点。
 */
static volatile uint8_t *command_bytes(struct oslab_vgpu *gpu)
{
    return (volatile uint8_t *)gpu->command_lease.cpu;
}

/** @brief 从 source 的字节偏移 offset 读取小端 32 位字段。
 * @param source 调用期间可以读取的源字节。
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
 * @param destination 本次要清零的起始字节地址。
 * @param count 本次处理的字节数量。
 */
static void zero_bytes(volatile uint8_t *destination, size_t count)
{
    for (size_t index = 0; index < count; ++index) {
        destination[index] = 0;
    }
}

/** @brief 在有界轮询内等待 offset 寄存器等于 expected。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param offset 相对基址的字节偏移。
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

/* Status 归零后还要检查两条队列。确认之前，描述符和像素页都要留着。 */
static bool reset_complete(struct oslab_vgpu *gpu)
{
    if (!wait_u32(gpu, REG_STATUS, 0))
        return false;
    for (uint32_t i = 0; i < 2; ++i) {
        gpu->registers[REG_QUEUE_SEL / 4] = i;
        __asm__ volatile("fence iorw, iorw" ::: "memory");
        if (!wait_u32(gpu, REG_QUEUE_READY, 0))
            return false;
    }
    return true;
}

/** @brief 设备停止使用后解除 lease 的固定并释放，成功清空句柄。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param lease 本次操作所涉及的 DMA 内存租约。
 * @param pinned 此租约配对 pin/unpin 所需的固定状态。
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
 * @param gpu 设备状态和本次会话拥有的队列、租约。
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
 * @param gpu 设备状态和本次会话拥有的队列、租约。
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
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param bytes 本次访问的字节数。
 * @param lease 本次操作所涉及的 DMA 内存租约。
 * @return 分配成功且 CPU 视图可容纳所需字节时为真。
 */
static bool allocate_lease(struct oslab_vgpu *gpu, size_t bytes, struct oslab_vgpu_lease *lease)
{
    return gpu->dma.allocate(gpu->dma_context, bytes, 4096, lease) && lease->cpu != NULL &&
           lease->bytes >= bytes;
}

/* 分配并固定队列页，通过 HAL 获取各区间 GPA，再写入 MMIO。
 * QueueReady 确认前不认为队列已建立；不把 CPU 虚拟指针直接交给设备。 */
/** @brief 选择 index 指定的队列，固定队列租约并将队列指针与固定状态交给调用者。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param index 在设备上选择的协议队列编号。
 * @param lease 本次操作所涉及的 DMA 内存租约。
 * @param out_queue 成功时接收所配置队列的 CPU 视图。
 * @param out_pinned 记录设备是否已取得此次固定。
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
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param queue 参与操作的分离环队列。
 * @param request 要复制到共享区的协议请求。
 * @param request_size 请求占用的字节数。
 * @param response_size 为设备响应预留的字节数。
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
    queue->descriptors[0] = (struct vgpu_desc){request_gpa, (uint32_t)request_size, DESC_F_NEXT, 1};
    queue->descriptors[1] =
        (struct vgpu_desc){response_gpa, (uint32_t)response_size, DESC_F_WRITE, 0};
    /* head 是可用环槽，写入的 0 是请求链首个描述符的编号。 */
    uint16_t head = queue->next_available % QUEUE_SIZE;
    queue->available_ring[head] = 0;
    __asm__ volatile("fence rw, w" ::: "memory");
    ++queue->next_available;
    queue->available_index = queue->next_available;
    __asm__ volatile("fence rw, rw" ::: "memory");
    /* 控制命令走队列 0，光标命令走队列 1。 */
    gpu->registers[REG_QUEUE_SEL / 4] = queue == gpu->control_queue ? 0u : 1u;
    gpu->registers[REG_QUEUE_NOTIFY / 4] = queue == gpu->control_queue ? 0u : 1u;
    /* 设备异步完成；轮询次数不能证明失败。实际used发布前始终保持DMA固定，
     * 无法完成的设备由宿主运行期限暴露，不把正常的较慢响应误判成失败。 */
    while (queue->used_index == queue->last_used) {
        gpu->dma.yield(gpu->dma_context);
    }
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
    gpu->dma.unpin(gpu->dma_context, &gpu->command_lease);
    gpu->command_pinned = false;
    return valid;
}

/* 下列2D命令构造移植自RT-Thread的同名函数，去掉RT设备/类型依赖。
 * 请求先复制到真实DMA命令页；所有响应按fence确认后才返回调用处。 */
/** @brief 向控制队列发送 bytes 字节请求，等待带正确 fence 的无载荷成功响应。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param request 要复制到共享区的协议请求。
 * @param bytes 本次访问的字节数。
 * @return 收到带本次 fence 的无载荷成功响应时为真。
 */
static bool virtio_gpu_ctrl_send_command(struct oslab_vgpu *gpu, const void *request, size_t bytes)
{
    return submit(gpu, gpu->control_queue, request, bytes, sizeof(struct virtio_gpu_ctrl_hdr),
                  VIRTIO_GPU_RESP_OK_NODATA, true);
}

/** @brief 用 resource_id 在设备端创建 width 乘 height 的 BGRA 二维资源。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @param width 输入图像的像素宽度。
 * @param height 输入图像的像素高度。
 * @return 设备成功建立该资源时为真。
 */
static bool virtio_gpu_create_2d_resource(struct oslab_vgpu *gpu, uint32_t resource_id,
                                          uint32_t width, uint32_t height)
{
    /* req 清零使原点、保留字段与未使用的上下文字段均有确定值。 */
    struct virtio_gpu_resource_create_2d req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_CREATE_2D;
    req.resource_id = resource_id;
    req.format = VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM;
    req.width = width;
    req.height = height;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 提交解除 resource_id 引用的命令，等待设备确认。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @return 设备确认解除资源引用时为真。
 */
static bool virtio_gpu_unref_resource(struct oslab_vgpu *gpu, uint32_t resource_id)
{
    struct virtio_gpu_resource_unref req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_UNREF;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 通过一个连续的 DMA 区间，把 lease 的前 size 字节绑定到 resource_id。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @param lease 本次操作所涉及的 DMA 内存租约。
 * @param size 本次操作要求的范围大小。
 * @return 地址翻译有效且设备确认绑定时为真。
 */
static bool virtio_gpu_attach_backing_resource(struct oslab_vgpu *gpu, uint32_t resource_id,
                                               const struct oslab_vgpu_lease *lease, size_t size)
{
    struct {
        struct virtio_gpu_resource_attach_backing req;
        struct virtio_gpu_mem_entry mem;
    } req = {0};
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

/** @brief 从指定资源分离 guest backing，等待成功响应。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @return 设备确认已分离 backing 时为真。
 */
static bool virtio_gpu_detach_backing_resource(struct oslab_vgpu *gpu, uint32_t resource_id)
{
    struct virtio_gpu_resource_detach_backing req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_DETACH_BACKING;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 令固定输出 0 扫描 resource_id 中从原点起的 width 乘 height 像素。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @param width 输入图像的像素宽度。
 * @param height 输入图像的像素高度。
 * @return 设备确认目标输出的设置时为真。
 */
static bool virtio_gpu_set_scanout(struct oslab_vgpu *gpu, uint32_t resource_id, uint32_t width,
                                   uint32_t height)
{
    struct virtio_gpu_set_scanout req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_SET_SCANOUT;
    req.r.width = width;
    req.r.height = height;
    req.scanout_id = 0;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 刷新 resource_id 的整帧区域，使已上传像素可见。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @param width 输入图像的像素宽度。
 * @param height 输入图像的像素高度。
 * @return 设备确认完成矩形刷新时为真。
 */
static bool virtio_gpu_flush_resource(struct oslab_vgpu *gpu, uint32_t resource_id, uint32_t width,
                                      uint32_t height)
{
    struct virtio_gpu_resource_flush req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_RESOURCE_FLUSH;
    req.r.width = width;
    req.r.height = height;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/** @brief 从 backing 偏移零开始，把 width 乘 height 的区域上传到宿主资源。
 * @param gpu 设备状态和本次会话拥有的队列、租约。
 * @param resource_id 设备端当前操作的二维资源编号。
 * @param width 输入图像的像素宽度。
 * @param height 输入图像的像素高度。
 * @return 设备确认像素已上传时为真。
 */
static bool virtio_gpu_transfer_to_host_2d(struct oslab_vgpu *gpu, uint32_t resource_id,
                                           uint32_t width, uint32_t height)
{
    struct virtio_gpu_transfer_to_host_2d req = {0};
    req.hdr.type = VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D;
    req.r.width = width;
    req.r.height = height;
    req.offset = 0;
    req.resource_id = resource_id;
    return virtio_gpu_ctrl_send_command(gpu, &req, sizeof(req));
}

/* 依次验证端点、复位、协商 VERSION_1、分配命令区并建立控制/光标队列。 */
/* 在空 gpu 实例上使用 registers 及 dma/context 开始现代 Virtio 协商。 */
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
    registers[REG_STATUS / 4] = STATUS_ACKNOWLEDGE;
    registers[REG_STATUS / 4] |= STATUS_DRIVER;
    /* features_high 为特性字 1，其第 0 位是全局第 32 位 VERSION_1。 */
    registers[REG_DEVICE_FEATURES_SEL / 4] = 1;
    uint32_t features_high = registers[REG_DEVICE_FEATURES / 4];
    if ((features_high & 1u) == 0) {
        return abort_initialization(gpu);
    }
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
    gpu->queues_ready = true;
    registers[REG_STATUS / 4] |= STATUS_DRIVER_OK;
    gpu->initialized = true;
    return true;
}

/* QEMU 要求 scanout 的每边至少 16 像素。只扩大设备侧的存储，
 * 不能从调用者的紧凑行里多读一个字节。 */
static uint32_t scanout_size(uint32_t logical)
{
    return logical < 16u ? 16u : logical;
}

static bool copy_frame(struct oslab_vgpu *gpu, struct oslab_vgpu_lease *lease, bool *pinned,
                       const uint8_t *source, uint32_t width, uint32_t height)
{
    /* 上一次传输已经完成。CPU 重新填图期间，旧画面仍由设备侧资源显示。 */
    if (*pinned) {
        gpu->dma.unpin(gpu->dma_context, lease);
        *pinned = false;
    }
    uint8_t *pixels = lease->cpu;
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
    if (!gpu->dma.pin(gpu->dma_context, lease))
        return false;
    *pinned = true;
    return true;
}

/* 提交一幅紧密 BGRA 帧，返回值表示设备是否确认本次更新。 */
bool oslab_vgpu_present(struct oslab_vgpu *gpu, const uint8_t *bgra, size_t byte_len,
                        uint32_t width, uint32_t height)
{
    /* 每个像素四字节，先用支持的宽高上界约束乘法，再核实总长度。 */
    if (gpu == NULL || bgra == NULL || !gpu->initialized || gpu->failed || width == 0 ||
        width > OSLAB_VGPU_MAX_WIDTH || height == 0 || height > OSLAB_VGPU_MAX_HEIGHT ||
        byte_len != (size_t)width * (size_t)height * 4u)
        return false;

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

    /* 首帧或尺寸变化：候选先完整上传；分配失败时旧scanout、尺寸和像素不变。 */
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

/* 关闭显示并请求复位，确认设备停止后回收驱动拥有的租约。 */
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
    gpu->registers[REG_STATUS / 4] = 0;
    /* 复位超时保留资源，防止 DMA 在回收之后继续写入。 */
    if (!reset_complete(gpu)) {
        gpu->failed = true;
        return false;
    }
    return reclaim_after_reset(gpu);
}
