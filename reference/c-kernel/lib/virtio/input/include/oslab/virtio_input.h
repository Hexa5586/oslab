/* SPDX-License-Identifier: MIT */
/* 已提供的 Virtio-MMIO v2 输入设备驱动。学生提供真实内核的设备发现、
 * MMIO 映射和 DMA HAL，驱动负责事件队列与原始 type/code/value 获取。
 * 原始事件到按键状态、字符或课程输入接口的转换由内核上层完成。 */
/** @file
 * @brief Virtio 输入端点的初始化、事件读取和 DMA 接入。
 */
#ifndef OSLAB_VIRTIO_INPUT_H
#define OSLAB_VIRTIO_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* CPU 映射和设备 GPA 分开记录；cookie 属于内核适配层，bytes 限定
 * DMA 区间。租约在设备访问期间要固定，停止设备后才能解除固定并释放。 */
/** @brief 一块由 CPU 和输入设备共享的内存及其分配凭据。 */
struct oslab_vinput_lease {
    /** @brief 标识此分配的适配层私有记录。 */
    void *cookie;
    /** @brief CPU 可访问的内核虚拟基址。 */
    void *cpu;
    /** @brief 租约允许访问的实际字节长度。 */
    size_t bytes;
    /** @brief 设备使用的 guest 物理基址。 */
    uint64_t gpa;
};

/* 学生接入的 HAL：管理分配/固定/翻译/释放，并在交给设备前和读取
 * 设备写入后执行 sync_for_device/sync_for_cpu。具体映射和缓存处理由
 * 内核按平台实现，驱动不会绕过 HAL 假定虚拟地址就是物理地址。 */
/** @brief 内核提供的设备页分配、借用、同步与等待操作。 */
struct oslab_vinput_dma_ops {
    /**
     * @brief 为一条队列取得 CPU 和设备都能访问的连续内存。
     * @param context 绑定此会话的内核分配器上下文。
     * @param bytes 请求的字节数，本驱动每条队列申请 4096 字节。
     * @param alignment 起点的字节对齐要求，本驱动传入 4096。
     * @param out 成功时填入实际范围、两种地址和归还时要用的凭据。
     * @return 分配成功返回 true，失败返回 false。取得内存后另调用 pin 开始设备借用。
     */
    bool (*allocate)(void *context, size_t bytes, size_t alignment,
                     struct oslab_vinput_lease *out);
    /**
     * @brief 开始一次设备借用，防止队列页在设备使用时被收回或移动。
     * @param context 与分配时配套的内核上下文。
     * @param lease 本次要固定的有效租约。
     * @return 成功返回 true，设备停止后需配对一次 unpin。失败返回 false，已分配的租约仍要归还。
     */
    bool (*pin)(void *context, struct oslab_vinput_lease *lease);
    /**
     * @brief 结束一次成功的固定。只有确认设备不再访问时才能调用。
     * @param context 与固定时配套的内核上下文。
     * @param lease 曾成功固定的租约，解除固定后仍需 release 归还内存。
     */
    void (*unpin)(void *context, struct oslab_vinput_lease *lease);
    /**
     * @brief 验证设备将访问的整个子区间，并转换成 guest 物理地址。
     * @param context 管理这份分配的内核上下文。
     * @param lease 当前队列已固定的内存。
     * @param offset 相对租约起点的字节偏移。
     * @param bytes 子区间字节数。
     * @param out_gpa 成功时接收设备地址，驱动另行检查对齐。
     * @return 区间合法且能转换返回 true，否则返回 false，调用者停止本轮配置。
     */
    bool (*gpa)(void *context, const struct oslab_vinput_lease *lease,
                size_t offset, size_t bytes, uint64_t *out_gpa);
    /**
     * @brief 向设备交接队列页，保证先前准备的描述符、环和缓冲对设备可见。
     * @param context 会话的内核上下文。
     * @param lease 当前队列的有效租约。
     * @param offset 相对租约起点的字节偏移。
     * @param bytes 要同步的字节数，可覆盖整个队列页。
     */
    void (*sync_for_device)(void *context,
                            const struct oslab_vinput_lease *lease,
                            size_t offset, size_t bytes);
    /**
     * @brief 向 CPU 交接设备已写入的部分，驱动分别同步已用环和事件数据。
     * @param context 会话的内核上下文。
     * @param lease 当前事件队列的有效租约。
     * @param offset 相对租约起点的字节偏移。
     * @param bytes 准备让 CPU 读取的字节数。
     */
    void (*sync_for_cpu)(void *context,
                         const struct oslab_vinput_lease *lease,
                         size_t offset, size_t bytes);
    /**
     * @brief 在设备停止访问且已解除固定后，向分配器归还内存。
     * @param context 管理该租约的内核上下文。
     * @param lease 待归还的原租约。
     * @return 归还成功返回 true，失败返回 false，保留可供再次尝试的凭据。
     */
    bool (*release)(void *context, struct oslab_vinput_lease *lease);
    /**
     * @brief 轮询复位状态时给出一次平台等待提示，可作短暂停顿。任务切换须由内核选择安全时机。
     * @param context 传给该会话的内核上下文，调用者随后仍会继续读设备状态。
     */
    void (*yield)(void *context);
};

/** @brief 分离环的 CPU 侧指针和游标，布局由驱动私有实现定义。 */
struct oslab_vinput_queue;

/* 每设备状态保存事件与状态队列租约；队列元数据嵌在 event_queue_state
 * 内，failed 标志禁止继续读取已发现非法完成记录的设备会话。 */
/** @brief 一台输入设备的寄存器、两份队列租约和事件消费状态。 */
struct oslab_vinput {
    /** @brief 指向 32 位 MMIO 窗口的 CPU 指针。 */
    volatile uint32_t *registers;
    /** @brief 启动时复制的 HAL 回调表。 */
    struct oslab_vinput_dma_ops dma;
    /** @brief 与回调表一起传回平台的分配器上下文。 */
    void *dma_context;
    /** @brief 包含事件环和可写事件缓冲的分配。 */
    struct oslab_vinput_lease event_queue_lease;
    /** @brief 为状态队列保留的分配，关闭时一并释放。 */
    struct oslab_vinput_lease status_queue_lease;
    /** @brief 指向本设备内部的事件队列元数据。 */
    struct oslab_vinput_queue *event_queue;
    /** @brief 为私有队列的指针和游标保留八个 64 位槽，大小由实现静态断言验证。 */
    uint64_t event_queue_state[8];
    /** @brief 协商后使用的槽数，为不超过设备上限的二次幂。 */
    uint16_t queue_size;
    /** @brief 相对事件页起点的第一个事件缓冲字节偏移。 */
    uint16_t event_data_offset;
    /** @brief 设备队列已成功启用并可读取。 */
    bool initialized;
    /** @brief 收到非法完成记录后停止消费时为真。 */
    bool failed;
    /** @brief 下标 0 对应事件队列，1 对应状态队列。每次 pin 成功后置位，unpin 后立即清除，便于重试清理。 */
    bool pinned[2];
};

/* Virtio 输入的八字节事件布局，含事件类型、键码和按压/释放等值。
 * 本结构是设备事件，不是已翻译的字符输入。 */
/** @brief 一条设备输入事件，顺序对应线格式的 2、2、4 字节字段。 */
struct oslab_vinput_event {
    /** @brief evdev 事件类别，例如按键或同步。 */
    uint16_t type;
    /** @brief 在类别内标识具体键、轴或同步边界。 */
    uint16_t code;
    /** @brief 有符号设备值，解释方式由 type 与 code 决定。 */
    int32_t value;
};

/**
 * @brief 查询 Virtio 输入设备的按键位图，不启动或复位队列。
 * @param[in,out] registers 由调用者独占配置访问的寄存器窗口，按 4 字节对齐，完整映射 4096 字节。
 * @param[in] code 按键编号。课程用 30（A 键）区分键盘与指针设备。位图上限为 128 字节，最多覆盖键码 0 到 1023。
 * @return 对应位为 1 时返回 `true`。设备不符、查询失败、越过实际位图或该位为零时返回 `false`。
 */
bool oslab_vinput_has_key(volatile uint32_t *registers, uint16_t code);

/**
 * @brief 复位输入设备，协商特性，配置两个队列并发布接收缓冲。
 * @param[in,out] input 专属于本次会话的可写实例，不能同时用于其他设备。
 * @param[in,out] registers 独占的 4096 字节输入设备窗口，按 4 字节对齐，保持映射直到停止。
 * @param[in] dma 完整的 DMA 回调表，使用期间一直有效。
 * @param[in,out] context 传给每个回调的上下文。遵守这张回调表的类型和生命周期要求。
 * @return 完成协商并发布事件缓冲时返回 `true`。若失败且实例已记录窗口地址，调用 oslab_vinput_shutdown() 处理部分建好的队列。
 */
bool oslab_vinput_init(struct oslab_vinput *input,
                       volatile uint32_t *registers,
                       const struct oslab_vinput_dma_ops *dma,
                       void *context);
/**
 * @brief 非阻塞地取一个设备已完成的事件，成功后把对应缓冲重新交给设备。
 * @param[in,out] input 已成功启动且仍在原地址的会话。
 * @param[out] out_event 非空可写地址，接收一个解码后的原始事件，成功后才能读取。
 * @return 读到一条完整有效的事件返回 `true`。无新事件、会话或参数无效时返回 `false`。
 */
bool oslab_vinput_next(struct oslab_vinput *input,
                       struct oslab_vinput_event *out_event);
/**
 * @brief 复位输入设备，确认状态和两条队列的 QueueReady 都归零后回收租约。
 * @param[in,out] input 与设备绑定的原会话，保持窗口和 DMA 上下文仍然可用。
 * @return 完成复位和回收时返回 `true`。超时或回收失败返回 `false`，不能假定所有 DMA 内存都已释放。
 */
bool oslab_vinput_shutdown(struct oslab_vinput *input);

#endif
