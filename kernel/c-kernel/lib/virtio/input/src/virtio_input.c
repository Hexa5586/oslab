/* SPDX-License-Identifier: MIT */
/* 已提供的输入设备队列实现：init 完成复位/协商与缓冲发布，next 从
 * used 队列获取一个原始事件并归还缓冲，shutdown 等设备停止后回收。
 * DMA 分配、地址翻译及同步由学生内核通过 HAL 接入。 */
/** @file
 * @brief Virtio-MMIO 输入设备的队列配置、事件读取与关闭。
 */
#include "oslab/virtio_input.h"

#include <stddef.h>

/* Virtio-MMIO v2 寄存器字节偏移，uint32_t 数组访问按 offset/4 索引。 */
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
/** @brief Virtio-MMIO v2 规定的字节偏移，用于读写设备协商及复位状态。 */
#define REG_STATUS 0x070u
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
/** @brief Virtio-MMIO v2 规定的字节偏移，用于输入设备专用配置窗口的起点。 */
#define REG_CONFIG 0x100u

/** @brief Virtio 状态寄存器的第 0 位表明驱动识别了设备。 */
#define STATUS_ACKNOWLEDGE 1u
/** @brief Virtio 状态寄存器的第 1 位表示驱动可以处理此类设备。 */
#define STATUS_DRIVER 2u
/** @brief Virtio 状态寄存器的第 2 位表示队列准备完毕，驱动可工作。 */
#define STATUS_DRIVER_OK 4u
/** @brief Virtio 状态寄存器的第 3 位用于确认双方接受所选特性。 */
#define STATUS_FEATURES_OK 8u
/** @brief Virtio 状态寄存器的第 7 位表示驱动初始化失败。 */
#define STATUS_FAILED 128u
/** @brief 输入设备协议规定队列 0 提供接收事件的缓冲。 */
#define QUEUE_EVENT 0u
/** @brief 协议规定队列 1 用于向设备发送状态，本驱动仅配置该队列。 */
#define QUEUE_STATUS 1u
/** @brief 本驱动上限选 64 个事件槽，使整套环与事件缓冲可装入一页。 */
#define QUEUE_LIMIT 64u
/** @brief 设备事件为 2 字节类型、2 字节码及 4 字节值，共 8 字节。 */
#define EVENT_BYTES 8u
/** @brief 描述符第 1 位为 WRITE，设备可填写输入事件。 */
#define DESC_F_WRITE 2u
/** @brief 实现选用的复位轮询次数上限，不代表固定的真实时间。 */
#define POLL_LIMIT 2000000u
/** @brief 输入协议同步事件类型值为零，用于标明更新边界等。 */
#define EV_SYN 0u
/** @brief 输入协议按键事件类型编号为 1。 */
#define EV_KEY 1u

/** @brief split virtqueue 的 16 字节 DMA 缓冲描述符。 */
struct vinput_desc {
    /** @brief 设备访问缓冲时使用的物理地址。 */
    uint64_t address;
    /** @brief 描述符允许访问的字节数。 */
    uint32_t length;
    /** @brief 链式连接及设备可写等属性位。 */
    uint16_t flags;
    /** @brief 只有 NEXT 置位时才解释的下一描述符下标。 */
    uint16_t next;
};

/** @brief 已用环的 8 字节条目，包含描述符编号和设备写入字节数。 */
struct vinput_used_elem {
    /** @brief 设备返回的已完成描述符链的头编号。 */
    uint32_t id;
    /** @brief 设备实际写入的字节数。 */
    uint32_t length;
};

_Static_assert(sizeof(struct vinput_desc) == 16u, "Virtio descriptor wire size drift");
_Static_assert(sizeof(struct vinput_used_elem) == 8u, "Virtio used element wire size drift");
_Static_assert(sizeof(struct oslab_vinput_event) == EVENT_BYTES,
               "Virtio input event wire size drift");

/* split virtqueue 三部分：描述符描述 DMA 缓冲，available 交给设备，
 * used 由设备填写；驱动用本地序号分别追踪发布与消费。 */
/** @brief 在 CPU 中保存一张队列页的各段指针和本地消费进度。 */
struct oslab_vinput_queue {
    /** @brief 环中各 DMA 缓冲的描述符表。 */
    struct vinput_desc *descriptors;
    /** @brief 驱动控制的通知标志。 */
    volatile uint16_t *available_flags;
    /** @brief 驱动已发布的累积 16 位序号。 */
    volatile uint16_t *available_index;
    /** @brief 向设备交付描述符链头编号的环。 */
    volatile uint16_t *available_ring;
    /** @brief 由设备填写的已用环通知标志。 */
    volatile uint16_t *used_flags;
    /** @brief 设备已发布的累积完成序号。 */
    volatile uint16_t *used_index;
    /** @brief 设备写入描述符编号与写入长度的环。 */
    volatile struct vinput_used_elem *used_ring;
    /** @brief 驱动本地记录的下一次发布序号。 */
    uint16_t next_available;
    /** @brief 驱动本地已消费到的完成序号。 */
    uint16_t last_used;
};

_Static_assert(sizeof(struct oslab_vinput_queue) <=
                   sizeof(((struct oslab_vinput *)0)->event_queue_state),
               "per-device queue metadata storage is too small");

/** @brief 按字节清零 bytes 的前 count 项，index 是当前清零位置。
 * @param bytes 要清零的起始字节指针。
 * @param count 本次处理的字节数量。
 */
static void zero_bytes(volatile uint8_t *bytes, size_t count)
{
    for (size_t index = 0; index < count; ++index) {
        bytes[index] = 0;
    }
}

/** @brief 在受限的单页队列布局内，把 value 向上对齐到二次幂 alignment。
 * @param value 待向上对齐的字节位置。
 * @param alignment 对齐粒度，须为二次幂。
 * @return 不小于 value 且满足指定对齐的首个字节位置。
 */
static size_t align_up(size_t value, size_t alignment)
{
    return (value + alignment - 1u) & ~(alignment - 1u);
}

/** @brief 选择 index 对应队列，从设备上限向下取可用的二次幂槽数填入 out_size。
 * @param input 与该设备绑定的输入会话状态。
 * @param index 在设备上选择的协议队列编号。
 * @param out_size 成功时返回选择的队列槽数。
 * @return 有至少两个可用槽并已写入所选大小时为真。
 */
static bool get_queue_size(struct oslab_vinput *input, uint32_t index,
                           uint16_t *out_size)
{
    input->registers[REG_QUEUE_SEL / 4u] = index;
    /* maximum 是设备上限，少于本实现要求的两个槽即不能使用。 */
    uint32_t maximum = input->registers[REG_QUEUE_NUM_MAX / 4u];
    if (maximum < 2u) {
        return false;
    }
    /* size 同时受设备和本驱动限制。power_of_two 从 1 倍增至不超过 size 的最大值。 */
    uint32_t size = maximum < QUEUE_LIMIT ? maximum : QUEUE_LIMIT;
    uint32_t power_of_two = 1u;
    while ((power_of_two << 1u) <= size) {
        power_of_two <<= 1u;
    }
    *out_size = (uint16_t)power_of_two;
    return true;
}

/* 一页内依次排布描述符、available、used 和事件数据，并按协议对齐。
 * 事件描述符设 WRITE 允许设备写入，所有缓冲先发布到 available；状态
 * 队列只配置地址，不发布事件接收缓冲。 */
/** @brief 在 lease 中构造 size 槽的队列，event_queue 决定是否向设备发布事件缓冲。
 * @param input 与该设备绑定的输入会话状态。
 * @param index 在设备上选择的协议队列编号。
 * @param lease 本次操作所涉及的 DMA 内存租约。
 * @param queue 参与操作的分离环队列。
 * @param size 该队列实际配置的槽数。
 * @param event_queue 为真时为每槽预先发布设备可写的事件缓冲。
 * @return 设备接受该队列的地址、布局和大小后为真。
 */
static bool configure_queue(struct oslab_vinput *input, uint32_t index,
                            struct oslab_vinput_lease *lease,
                            struct oslab_vinput_queue *queue,
                            uint16_t size, bool event_queue)
{
    /* 申请并固定一张对齐到 4096 字节的基础页，任一步失败都不能启用队列。 */
    if (!input->dma.allocate(input->dma_context, 4096u, 4096u, lease) ||
        lease->cpu == NULL || lease->bytes < 4096u ||
        !input->dma.pin(input->dma_context, lease)) {
        return false;
    }
    input->pinned[index] = true;
    zero_bytes((volatile uint8_t *)lease->cpu, lease->bytes);
    /* base 是 CPU 视图。desc_offset 从页首开始，avail_offset 紧跟描述符表。 */
    uint8_t *base = (uint8_t *)lease->cpu;
    size_t desc_offset = 0;
    size_t avail_offset = (size_t)size * sizeof(struct vinput_desc);
    /* 环头的 flags、index 各占 2 字节，available 每槽 2 字节，used 每槽 8 字节。 */
    size_t used_offset = align_up(avail_offset + 4u + (size_t)size * 2u, 4u);
    size_t data_offset = align_up(used_offset + 4u + (size_t)size * 8u, 16u);
    /* data_offset 按 16 字节对齐。required 将最后一个事件也纳入边界检查。 */
    size_t required = data_offset + (size_t)size * EVENT_BYTES;
    if (required > lease->bytes) {
        return false;
    }
    queue->descriptors = (struct vinput_desc *)(base + desc_offset);
    queue->available_flags = (volatile uint16_t *)(base + avail_offset);
    queue->available_index = queue->available_flags + 1;
    queue->available_ring = queue->available_index + 1;
    queue->used_flags = (volatile uint16_t *)(base + used_offset);
    queue->used_index = queue->used_flags + 1;
    queue->used_ring = (volatile struct vinput_used_elem *)(queue->used_index + 1);
    queue->next_available = 0;
    queue->last_used = 0;

    /* 三个 GPA 是设备访问相应区域的起点，HAL 分别验证范围以及 16/2/4 字节对齐。 */
    uint64_t desc_gpa = 0;
    uint64_t avail_gpa = 0;
    uint64_t used_gpa = 0;
    if (!input->dma.gpa(input->dma_context, lease, desc_offset,
                        (size_t)size * sizeof(struct vinput_desc), &desc_gpa) ||
        !input->dma.gpa(input->dma_context, lease, avail_offset,
                        4u + (size_t)size * 2u, &avail_gpa) ||
        !input->dma.gpa(input->dma_context, lease, used_offset,
                        4u + (size_t)size * 8u, &used_gpa) ||
        (desc_gpa & 15u) != 0 || (avail_gpa & 1u) != 0 ||
        (used_gpa & 3u) != 0) {
        return false;
    }

    input->registers[REG_QUEUE_SEL / 4u] = index;
    /* 实际选中的队列仍须容得下 size 个槽。 */
    if (input->registers[REG_QUEUE_NUM_MAX / 4u] < size) {
        return false;
    }
    /* 单个 MMIO 寄存器只有 32 位，将每个 64 位 GPA 拆为低字与高字。 */
    input->registers[REG_QUEUE_NUM / 4u] = size;
    input->registers[REG_QUEUE_DESC_LOW / 4u] = (uint32_t)desc_gpa;
    input->registers[REG_QUEUE_DESC_HIGH / 4u] = (uint32_t)(desc_gpa >> 32);
    input->registers[REG_QUEUE_AVAIL_LOW / 4u] = (uint32_t)avail_gpa;
    input->registers[REG_QUEUE_AVAIL_HIGH / 4u] = (uint32_t)(avail_gpa >> 32);
    input->registers[REG_QUEUE_USED_LOW / 4u] = (uint32_t)used_gpa;
    input->registers[REG_QUEUE_USED_HIGH / 4u] = (uint32_t)(used_gpa >> 32);
    /* status 队列无须发布接收缓冲。对 event 队列，slot 指定一个独立的事件。 */
    if (event_queue) {
        input->event_data_offset = (uint16_t)data_offset;
        for (uint16_t slot = 0; slot < size; ++slot) {
            /* offset 是槽内事件在页中的偏移，buffer_gpa 是对应设备地址，翻译失败即停。 */
            uint64_t buffer_gpa = 0;
            size_t offset = data_offset + (size_t)slot * EVENT_BYTES;
            if (!input->dma.gpa(input->dma_context, lease, offset,
                                EVENT_BYTES, &buffer_gpa)) {
                return false;
            }
            queue->descriptors[slot] = (struct vinput_desc){
                .address = buffer_gpa,
                .length = EVENT_BYTES,
                .flags = DESC_F_WRITE,
                .next = 0,
            };
            queue->available_ring[slot] = slot;
        }
        __asm__ volatile("fence rw, w" ::: "memory");
        queue->next_available = size;
        *queue->available_index = size;
    }
    input->dma.sync_for_device(input->dma_context, lease, 0, lease->bytes);
    __asm__ volatile("fence rw, rw" ::: "memory");
    input->registers[REG_QUEUE_READY / 4u] = 1u;
    /* 只有设备读回 Ready 为 1，才表明它接受该队列。 */
    if (input->registers[REG_QUEUE_READY / 4u] != 1u) {
        return false;
    }
    return true;
}

/* 查询之前先识别设备，避免把其他设备的配置区当作键盘使用。 */
static bool input_window(volatile uint32_t *registers)
{
    return registers && registers[REG_MAGIC / 4u] == UINT32_C(0x74726976) &&
           registers[REG_VERSION / 4u] == 2u && registers[REG_DEVICE_ID / 4u] == 18u;
}

static bool config_query(volatile uint32_t *registers, uint8_t event_type,
                         uint8_t *bitmap, size_t capacity, size_t *out_size)
{
    /* config 按字节寻址。select、subselect 和 size 依次位于偏移 0、1、2。 */
    volatile uint8_t *config = (volatile uint8_t *)registers + REG_CONFIG;
    config[0] = 0x11u; /* VIRTIO_INPUT_CFG_EV_BITS */
    config[1] = event_type;
    __asm__ volatile("fence iorw, iorw" ::: "memory");
    /* size 大于调用方容量时不复制截断的位图。 */
    uint8_t size = config[2];
    if ((size_t)size > capacity) {
        return false;
    }
    /* 位图从配置偏移 8 开始，index 只遍历设备报告的有效字节。 */
    for (size_t index = 0; index < size; ++index) {
        bitmap[index] = config[8u + index];
    }
    *out_size = size;
    return true;
}

bool oslab_vinput_has_key(volatile uint32_t *registers, uint16_t code)
{
    uint8_t bitmap[128];
    size_t size;
    if (!input_window(registers) ||
        !config_query(registers, EV_KEY, bitmap, sizeof bitmap, &size))
        return false;
    size_t byte = code / 8u;
    return byte < size && (bitmap[byte] & (1u << (code % 8u))) != 0;
}

bool oslab_vinput_init(struct oslab_vinput *input,
                       volatile uint32_t *registers,
                       const struct oslab_vinput_dma_ops *dma,
                       void *context)
{
    /* 缺少任何一个必要 DMA 服务，都无法建立可安全交接的事件缓冲。 */
    if (input == NULL || registers == NULL || dma == NULL ||
        dma->allocate == NULL || dma->pin == NULL || dma->unpin == NULL ||
        dma->gpa == NULL || dma->sync_for_device == NULL ||
        dma->sync_for_cpu == NULL || dma->release == NULL ||
        dma->yield == NULL) {
        return false;
    }
    zero_bytes((volatile uint8_t *)input, sizeof(*input));
    if (!input_window(registers))
        return false;
    input->registers = registers;
    input->dma.allocate = dma->allocate;
    input->dma.pin = dma->pin;
    input->dma.unpin = dma->unpin;
    input->dma.gpa = dma->gpa;
    input->dma.sync_for_device = dma->sync_for_device;
    input->dma.sync_for_cpu = dma->sync_for_cpu;
    input->dma.release = dma->release;
    input->dma.yield = dma->yield;
    input->dma_context = context;
    registers[REG_STATUS / 4u] = 0;
    /* count 统计等待轮次。提前归零可开始协商，耗尽次数则返回失败。 */
    for (size_t count = 0; count < POLL_LIMIT; ++count) {
        if (registers[REG_STATUS / 4u] == 0) {
            break;
        }
        dma->yield(context);
        if (count + 1u == POLL_LIMIT) {
            return false;
        }
    }
    registers[REG_STATUS / 4u] = STATUS_ACKNOWLEDGE;
    registers[REG_STATUS / 4u] = STATUS_ACKNOWLEDGE | STATUS_DRIVER;
    registers[REG_DEVICE_FEATURES_SEL / 4u] = 1u;
    /* features 是特性字 1。其第 0 位是全局第 32 位 VERSION_1，缺失时拒绝协商。 */
    uint32_t features = registers[REG_DEVICE_FEATURES / 4u];
    if ((features & 1u) == 0) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    registers[REG_DRIVER_FEATURES_SEL / 4u] = 0;
    registers[REG_DRIVER_FEATURES / 4u] = 0;
    registers[REG_DRIVER_FEATURES_SEL / 4u] = 1u;
    registers[REG_DRIVER_FEATURES / 4u] = 1u; /* VIRTIO_F_VERSION_1 */
    registers[REG_STATUS / 4u] = STATUS_ACKNOWLEDGE | STATUS_DRIVER |
                                 STATUS_FEATURES_OK;
    /* FEATURES_OK 被设备清除表示它拒绝所选特性。 */
    if ((registers[REG_STATUS / 4u] & STATUS_FEATURES_OK) == 0) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }

    /* bitmap 按 virtio_input_config 的 128 字节联合体分配。两个 size 分别记录键与同步位图长度。 */
    uint8_t bitmap[128];
    zero_bytes(bitmap, sizeof(bitmap));
    size_t bitmap_size = 0;
    size_t syn_bitmap_size = 0;
    /* 键能力位图必须非空。同步位图的长度可为零。 */
    if (!config_query(registers, EV_SYN, bitmap, sizeof(bitmap), &syn_bitmap_size) ||
        !config_query(registers, EV_KEY, bitmap, sizeof(bitmap), &bitmap_size) ||
        bitmap_size == 0) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    (void)syn_bitmap_size; /* QEMU 会产生 EV_SYN，但不公布 SYN 支持位图。 */

    /* event_size 和 status_size 是各队列可用槽数，本实现要求相同。 */
    uint16_t event_size = 0;
    uint16_t status_size = 0;
    if (!get_queue_size(input, QUEUE_EVENT, &event_size) ||
        !get_queue_size(input, QUEUE_STATUS, &status_size) ||
        event_size != status_size) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    input->queue_size = event_size;
    input->event_queue = (struct oslab_vinput_queue *)input->event_queue_state;
    /* 事件队列元数据一直保存在设备实例中，准备失败时标记设备失败。 */
    if (!configure_queue(input, QUEUE_EVENT, &input->event_queue_lease,
                         input->event_queue, event_size, true)) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    /* unused_status_queue 仅用于完成状态队列的配置，本驱动不从它读取事件。 */
    struct oslab_vinput_queue unused_status_queue;
    zero_bytes((volatile uint8_t *)&unused_status_queue,
               sizeof(unused_status_queue));
    if (!configure_queue(input, QUEUE_STATUS, &input->status_queue_lease,
                         &unused_status_queue, status_size, false)) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    __asm__ volatile("fence rw, rw" ::: "memory");
    registers[REG_STATUS / 4u] = STATUS_ACKNOWLEDGE | STATUS_DRIVER |
                                 STATUS_FEATURES_OK | STATUS_DRIVER_OK;
    /* 只有设备接受 DRIVER_OK 才能通知它来取已发布的缓冲。 */
    if ((registers[REG_STATUS / 4u] & STATUS_DRIVER_OK) == 0) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    registers[REG_QUEUE_NOTIFY / 4u] = QUEUE_EVENT;
    input->initialized = true;
    return true;
}

/* 先同步 used 区并观察设备完成序号，再验证 descriptor id 和长度。
 * 同步对应数据后按小端解码事件，将原描述符重新发布，避免为每个事件
 * 再分配内存；无完成记录立即返回 false。 */
/* 尝试把一个已完成的原始事件解码到 out_event，并将该槽送回设备。 */
bool oslab_vinput_next(struct oslab_vinput *input,
                       struct oslab_vinput_event *out_event)
{
    /* 缺少有效会话或输出位置时不能从设备消费。 */
    if (input == NULL || out_event == NULL || !input->initialized ||
        input->failed) {
        return false;
    }
    /* queue 定位事件环。used_offset 由与配置时相同的 4 字节对齐布局推得。 */
    struct oslab_vinput_queue *queue = input->event_queue;
    size_t used_offset = align_up((size_t)input->queue_size *
                                      sizeof(struct vinput_desc) + 4u +
                                      (size_t)input->queue_size * 2u,
                                  4u);
    input->dma.sync_for_cpu(input->dma_context, &input->event_queue_lease,
                            used_offset, 4u +
                                (size_t)input->queue_size * 8u);
    __asm__ volatile("fence r, rw" ::: "memory");
    /* used_index 与 last_used 相同表示没有新事件，本次非阻塞读取即结束。 */
    if (*queue->used_index == queue->last_used) {
        return false;
    }
    __asm__ volatile("fence r, rw" ::: "memory");
    /* used 是当前环槽的编号和长度，越界编号或短事件都会使会话停止接收。 */
    struct vinput_used_elem used = queue->used_ring[queue->last_used % input->queue_size];
    if (used.id >= input->queue_size || used.length != EVENT_BYTES) {
        input->failed = true;
        return false;
    }
    /* data 定位已验证槽的数据，读前通过 HAL 同步其 8 字节。 */
    volatile uint8_t *data =
        (volatile uint8_t *)input->event_queue_lease.cpu + input->event_data_offset +
        (size_t)used.id * EVENT_BYTES;
    input->dma.sync_for_cpu(input->dma_context, &input->event_queue_lease,
                            input->event_data_offset +
                                (size_t)used.id * EVENT_BYTES,
                            EVENT_BYTES);
    /* raw_value 取事件的后四字节，前两个小端半字分别给出类型、码。 */
    uint32_t raw_value = (uint32_t)data[4] | ((uint32_t)data[5] << 8) |
                         ((uint32_t)data[6] << 16) | ((uint32_t)data[7] << 24);
    out_event->type = (uint16_t)((uint16_t)data[0] | ((uint16_t)data[1] << 8));
    out_event->code = (uint16_t)((uint16_t)data[2] | ((uint16_t)data[3] << 8));
    out_event->value = (int32_t)raw_value;
    /* slot 是已消费的描述符编号，发布回 available 后设备可再次写入。 */
    uint16_t slot = (uint16_t)used.id;
    queue->available_ring[queue->next_available % input->queue_size] = slot;
    __asm__ volatile("fence rw, w" ::: "memory");
    ++queue->next_available;
    *queue->available_index = queue->next_available;
    input->dma.sync_for_device(input->dma_context, &input->event_queue_lease,
                               0, input->event_queue_lease.bytes);
    __asm__ volatile("fence rw, rw" ::: "memory");
    ++queue->last_used;
    input->registers[REG_QUEUE_SEL / 4u] = QUEUE_EVENT;
    input->registers[REG_QUEUE_NOTIFY / 4u] = QUEUE_EVENT;
    return true;
}

/* 只有成功 pin 的队列才需要 unpin。即使 release 要重试也只解除一次。 */
static bool return_queue(struct oslab_vinput *input, unsigned index,
                         struct oslab_vinput_lease *lease)
{
    if (!lease->cpu)
        return true;
    if (input->pinned[index]) {
        input->dma.unpin(input->dma_context, lease);
        input->pinned[index] = false;
    }
    if (!input->dma.release(input->dma_context, lease))
        return false;
    *lease = (struct oslab_vinput_lease){0};
    return true;
}

bool oslab_vinput_shutdown(struct oslab_vinput *input)
{
    if (!input || !input->registers)
        return false;
    /* 即使收到错误的完成记录，仍可请求复位。开始关闭后禁止再次消费。 */
    input->initialized = false;
    input->registers[REG_STATUS / 4u] = 0;
    /* reset_complete 汇总观察状态。count 限制轮询次数，queue 走过两个队列。 */
    bool reset_complete = false;
    for (size_t count = 0; count < POLL_LIMIT; ++count) {
        bool queues_stopped = true;
        for (uint32_t queue = 0; queue < 2u; ++queue) {
            input->registers[REG_QUEUE_SEL / 4u] = queue;
            /* 任一队列仍为 Ready 就清除 queues_stopped，本轮不能确认复位。 */
            if (input->registers[REG_QUEUE_READY / 4u] != 0u) {
                queues_stopped = false;
            }
        }
        if (input->registers[REG_STATUS / 4u] == 0u && queues_stopped) {
            reset_complete = true;
            break;
        }
        input->dma.yield(input->dma_context);
    }
    if (!reset_complete)
        return false;
    bool events = return_queue(input, QUEUE_EVENT, &input->event_queue_lease);
    bool status = return_queue(input, QUEUE_STATUS, &input->status_queue_lease);
    return events && status;
}
