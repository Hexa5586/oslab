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

/**
 * @brief 按字节清零驱动状态或队列内存，使用 volatile 保留每次写入。
 * @param bytes 可连续写入的起点，调用期间由驱动独占。
 * @param count 要清零的字节数，为 0 时不访问内存。
 */
static void zero_bytes(volatile uint8_t *bytes, size_t count)
{
    /* 操作范围由实际分配长度或对象大小给出，不能用队列槽数代替字节数。 */
    for (size_t index = 0; index < count; ++index) {
        bytes[index] = 0;
    }
}

/**
 * @brief 在单页队列布局内，将字节位置向上对齐。
 * @param value 待对齐的页内字节偏移。
 * @param alignment 按字节计的对齐粒度，须为正的二次幂。
 * @return 返回不小于 value 且满足指定对齐的第一个位置。
 */
static size_t align_up(size_t value, size_t alignment)
{
    /* 先补上最多可能缺少的字节数，再清掉低位。原本已对齐的值不会被推进到下一块。 */
    return (value + alignment - 1u) & ~(alignment - 1u);
}

/**
 * @brief 选择协议队列，求出设备和驱动都能容纳的最大二次幂槽数。
 * @param input 已完成特性协商的输入会话。
 * @param index 协议队列号，事件队列为 0，状态队列为 1。
 * @param out_size 成功时写入 2 到 QUEUE_LIMIT 间的槽数，失败时保持原值。
 * @return 至少有两个槽返回 true。队列缺失或设备容量过小返回 false。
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
/**
 * @brief 在一份 DMA 租约中构造分离环，写入设备寄存器并检查队列就绪状态。
 * @param input 记录分配和固定进度的输入会话，失败后保留它供 shutdown 清理。
 * @param index 协议队列号，0 为事件，1 为状态。
 * @param lease 接收本队列的内存和归还凭据，留在 input 中直到释放成功。
 * @param queue 接收 CPU 访问各环的指针和游标，事件队列须持久保存，状态队列只在配置时使用。
 * @param size 已选定的队列槽数，为 2 至 QUEUE_LIMIT 之间的二次幂。
 * @param event_queue 为真时给每个描述符配置设备可写的事件缓冲，并一次性发布。
 * @return 配置成功且读回 Ready 为 1 时返回 true。分配、固定、布局、地址或设备检查失败返回 false。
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
    /* 固定成功立刻记账。后面的范围检查或设备配置仍可能失败，关停时据此决定是否需要 unpin。 */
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
    /* CPU 指针以虚拟地址 base 为基准。各环先放 flags 和 index，真正的环槽紧跟在它们后面。 */
    queue->descriptors = (struct vinput_desc *)(base + desc_offset);
    queue->available_flags = (volatile uint16_t *)(base + avail_offset);
    queue->available_index = queue->available_flags + 1;
    queue->available_ring = queue->available_index + 1;
    queue->used_flags = (volatile uint16_t *)(base + used_offset);
    queue->used_index = queue->used_flags + 1;
    queue->used_ring = (volatile struct vinput_used_elem *)(queue->used_index + 1);
    queue->next_available = 0;
    queue->last_used = 0;

    /* 三个 GPA 是设备访问各区域的起点。HAL 分别验证范围，驱动再检查 16、2、4 字节对齐。 */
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
        /* 设备依据 available_index 判断能取多少个槽。先写完全部描述符和槽号，再将序号从 0 推进到 size。 */
        __asm__ volatile("fence rw, w" ::: "memory");
        queue->next_available = size;
        *queue->available_index = size;
    }
    /* 两类队列都要同步页内容。写入 Ready 后，不能再把这张页当作普通空闲内存。 */
    input->dma.sync_for_device(input->dma_context, lease, 0, lease->bytes);
    __asm__ volatile("fence rw, rw" ::: "memory");
    input->registers[REG_QUEUE_READY / 4u] = 1u;
    /* 只有设备读回 Ready 为 1，才表明它接受该队列。 */
    if (input->registers[REG_QUEUE_READY / 4u] != 1u) {
        return false;
    }
    return true;
}

/**
 * @brief 查询输入配置前先识别设备，避免把其他设备的配置区当作键盘。
 * @param registers 已映射、按 4 字节对齐的 MMIO 窗口，允许传 NULL 表示无设备。
 * @return 窗口非空、魔数正确、传输版本为 2 且设备类型为输入设备 18 时返回 true。
 */
static bool input_window(volatile uint32_t *registers)
{
    /* 寄存器常量按字节给出，访问 uint32_t 数组时须除以 4。短路判断先排除空窗口。 */
    return registers && registers[REG_MAGIC / 4u] == UINT32_C(0x74726976) &&
           registers[REG_VERSION / 4u] == 2u && registers[REG_DEVICE_ID / 4u] == 18u;
}

/**
 * @brief 在独占的输入配置窗口中选择一种事件类型，并读回设备的能力位图。
 * @param registers 已确认属于输入设备的寄存器窗口。
 * @param event_type 查询的事件类别，当前驱动使用 EV_SYN 或 EV_KEY。
 * @param bitmap 接收完整位图的内核缓冲区。
 * @param capacity 缓冲区可写字节数，调用处使用 128 字节。
 * @param out_size 成功时接收设备报告的有效字节数，可能为零。
 * @return 位图装得下返回 true。超过容量返回 false，不复制任何位图字节，也不更新长度。
 */
static bool config_query(volatile uint32_t *registers, uint8_t event_type,
                         uint8_t *bitmap, size_t capacity, size_t *out_size)
{
    /* config 按字节寻址。select、subselect 和 size 依次位于偏移 0、1、2。 */
    volatile uint8_t *config = (volatile uint8_t *)registers + REG_CONFIG;
    config[0] = 0x11u; /* VIRTIO_INPUT_CFG_EV_BITS */
    config[1] = event_type;
    /* 选择器和子选择器都是设备寄存器，要让两次写入先于接下来读取本次查询的长度。 */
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

/**
 * @brief 根据 EV_KEY 能力位图判断设备是否支持指定的物理按键，不启动队列。
 * @param registers 独占配置访问的 4096 字节 MMIO 窗口，按 4 字节对齐。
 * @param code 按键编号，课程用 30 对应的 A 键识别键盘。
 * @return 查询成功且对应位为 1 返回 true，窗口无效、查询失败、编号超出位图或未置位返回 false。
 */
bool oslab_vinput_has_key(volatile uint32_t *registers, uint16_t code)
{
    uint8_t bitmap[128];
    size_t size;
    if (!input_window(registers) ||
        !config_query(registers, EV_KEY, bitmap, sizeof bitmap, &size))
        return false;
    /* 每字节描述八个键。先检查设备实际返回的长度，再用余数定位字节内的位，绝不读取未填的尾部。 */
    size_t byte = code / 8u;
    return byte < size && (bitmap[byte] & (1u << (code % 8u))) != 0;
}

/**
 * @brief 复位设备、协商传输特性、配置两条队列并通知设备接收事件。
 * @param input 非活动且由本会话独占的实例。启动后须一直留在原地址，直到成功停止。
 * @param registers 已映射的 4096 字节输入设备窗口，按 4 字节对齐，停止前保持有效。
 * @param dma 完整的 DMA 回调表，函数指针复制到会话内。
 * @param context 回调共享的内核上下文，释放最后一条队列前保持可用。
 * @return 设备接受 DRIVER_OK 且已通知事件队列时返回 true。失败返回 false，已记录窗口时须经 shutdown 回收。
 */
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
    /* 从这里起即使启动失败，也能通过保存的寄存器窗口、回调和上下文执行复位与清理。 */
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
    /* 先报告识别成功，再表明驱动愿意接管。后续状态写入须保留已经通过的步骤。 */
    registers[REG_STATUS / 4u] = STATUS_ACKNOWLEDGE;
    registers[REG_STATUS / 4u] = STATUS_ACKNOWLEDGE | STATUS_DRIVER;
    registers[REG_DEVICE_FEATURES_SEL / 4u] = 1u;
    /* features 是特性字 1。其第 0 位是全局第 32 位 VERSION_1，缺失时拒绝协商。 */
    uint32_t features = registers[REG_DEVICE_FEATURES / 4u];
    if ((features & 1u) == 0) {
        registers[REG_STATUS / 4u] |= STATUS_FAILED;
        return false;
    }
    /* 低 32 位不选择额外特性，高 32 位只选择 VERSION_1。两次都要先选特性字再写内容。 */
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
    /* 这个指针指向 input 自己的内部存储，直接复制或移动 input 会使它仍指向旧实例。 */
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
    /* 两条队列都就绪后才宣布驱动可用。若第二条队列准备失败，第一条也要等设备复位后才能回收。 */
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
/**
 * @brief 非阻塞地解码一条已完成的原始事件，再把原描述符交回设备复用，无需每次分配内存。
 * @param input 已成功启动、仍在原地址的输入会话。
 * @param out_event 接收类型、代码和值的可写内核地址，只在返回 true 后读取。
 * @return 完整取到事件返回 true。没有新记录、参数或会话无效返回 false，非法完成记录还会使会话停止读取。
 */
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
    /* 先观察设备推进了完成序号，再读取该位置的条目。环中位置按消费序号算，数据槽则由设备返回的 id 指定。 */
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
    /* 设备看到新的 available_index 就能复用原缓冲。先读完事件并写好环槽，再公布新序号。 */
    __asm__ volatile("fence rw, w" ::: "memory");
    ++queue->next_available;
    *queue->available_index = queue->next_available;
    input->dma.sync_for_device(input->dma_context, &input->event_queue_lease,
                               0, input->event_queue_lease.bytes);
    __asm__ volatile("fence rw, rw" ::: "memory");
    /* 本地消费序号和发布序号独立推进，均按 16 位回绕。访问数组时才对实际槽数取余。 */
    ++queue->last_used;
    input->registers[REG_QUEUE_SEL / 4u] = QUEUE_EVENT;
    input->registers[REG_QUEUE_NOTIFY / 4u] = QUEUE_EVENT;
    return true;
}

/**
 * @brief 在已确认设备复位后归还一条队列。允许只分配未固定，或上次归还未完成。
 * @param input 仍持有有效 DMA 回调和上下文的会话。
 * @param index 与本租约对应的协议队列号，用于读取固定标记。
 * @param lease 原租约，释放成功后清零。
 * @return 没有待归还内存或已经归还成功返回 true，释放失败返回 false，可稍后重试。
 */
static bool return_queue(struct oslab_vinput *input, unsigned index,
                         struct oslab_vinput_lease *lease)
{
    if (!lease->cpu)
        return true;
    /* 只对曾经固定成功的租约解除一次固定。即使 release 失败，重试也不会重复调用 unpin。 */
    if (input->pinned[index]) {
        input->dma.unpin(input->dma_context, lease);
        input->pinned[index] = false;
    }
    if (!input->dma.release(input->dma_context, lease))
        return false;
    *lease = (struct oslab_vinput_lease){0};
    return true;
}

/**
 * @brief 停止消费并复位设备，确认两条队列都不再工作后才回收内存。
 * @param input 启动时的原实例，寄存器窗口和 DMA 回调仍可用。
 * @return 复位完成且两份租约都已归还返回 true，实例无效、等待超时或回收失败返回 false。失败时须保留未收回的资源。
 */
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
    /* 超时时设备可能仍在读写队列页，绝不能解除固定，也不能交给其他用途。 */
    if (!reset_complete)
        return false;
    /* 分别尝试归还两份租约。即使第一份归还失败，另一份仍可释放，重试时会跳过已归还的队列。 */
    bool events = return_queue(input, QUEUE_EVENT, &input->event_queue_lease);
    bool status = return_queue(input, QUEUE_STATUS, &input->status_queue_lease);
    return events && status;
}
