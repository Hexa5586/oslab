/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 把 Virtio 键盘接到已有的 DMA 回调，按完整更新交付事件。
 */
#ifndef OSLAB_INPUT_H
#define OSLAB_INPUT_H

#include <oslab/virtio_gpu.h>
#include <oslab/virtio_input.h>

/** @brief RV64 内核按小端布局交给用户的 16 字节记录。一次按键更新通常还会带一条同步记录。 */
struct oslab_input_record {
    uint16_t type, code; /**< type 指定事件类别，code 指定类内编号。两者均为 0 时本次更新结束。 */
    int32_t value; /**< 设备上报的有符号事件值。若为溢出记录，此处保存丢弃条数。 */
    uint16_t source, flags; /**< source 为来源编号，键盘 1、指针 2、合成记录 0。只有溢出记录将 flags 的最低位置 1。 */
    uint32_t sequence; /**< 队列按接收顺序分配的序号，在 32 位上回绕。被丢弃的记录同样占用序号。 */
};

_Static_assert(sizeof(struct oslab_input_record) == 16, "input record size");

/** @brief 先全部清零。收到 SYN_REPORT 后才把暂存区中的整组记录交给读取方。 */
struct oslab_input_events {
    struct oslab_input_record records[64], pending[16]; /**< records 环形存放完整更新，pending 暂存当前组，含结束标记最多 16 条。 */
    size_t head, count, used; /**< head 是环中第一条未读记录的下标，count 是可交付条数，used 是暂存条数。 */
    uint32_t sequence; /**< 下一条原始事件或合成溢出记录使用的序号，初值为 0。 */
    int32_t dropping; /**< 为 0 表示正常收集，非零表示正丢弃超长组，累计损失条数在 INT32_MAX 处饱和。 */
};

/** @brief 输入设备和两条队列的分配记录。回调保存了对象内部地址，启动后须留在原处直到成功停止。 */
struct oslab_input {
    struct oslab_vinput device; /**< 负责 MMIO、事件接收队列和状态队列的底层驱动会话。 */
    const struct oslab_vgpu_dma_ops *ops; /**< 内核提供的 DMA 回调表。非空表示仍在使用或尚有清理工作。 */
    void *context; /**< 与 ops 配套的内核上下文，调用内核 DMA 服务时原样传回。 */
    struct oslab_vgpu_lease queues[2]; /**< 为两条队列各保存一份原始租约。底层输入租约通过 cookie 指回对应位置。 */
    uint16_t source; /**< 写入每条原始记录的设备来源编号，键盘用 1，指针设备用 2。 */
};

/**
 * @brief 把一个输入设备接入内核。键盘模式先检查 A 键，再从 `oslab_dma_ops` 取得 DMA 服务。
 * @param[in,out] input 首次使用时全部清零。必须提供非空的可写对象，直到成功停止前都留在原地址。
 * @param[in,out] registers 该设备已映射的寄存器窗口，按 4 字节对齐。使用期间独占整个 4096 字节窗口。
 * @param[in] source 1 表示键盘，2 表示指针设备。只接受这两个值。实验中的键盘传 1。
 * @return 成功返回 `true`。参数无效、已在使用、能力不符或设备准备失败返回 `false`。
 * @note 启动失败后若 `input->ops` 仍非空，须保留对象和内存，确认设备已停止再回收。
 */
bool oslab_input_start(struct oslab_input *input, volatile uint32_t *registers, uint16_t source);

/**
 * @brief 在设备确认复位后，归还两条队列及其占用的内存。
 * @param[in,out] input 当初启动的同一实例，不可用结构体副本替代。
 * @return 成功或实例已停用返回 `true`。空指针或停止失败返回 `false`，失败时保留原实例和未收回的页。
 */
bool oslab_input_stop(struct oslab_input *input);

/**
 * @brief 收取已经到达的原始事件，不等下一次按键。
 * @param[in,out] input 仍在原地址的已启动设备。一次至多处理 32 条原始事件。
 * @param[in,out] events 调用者持有的事件队列，首次使用前清零。保留尚未收完整的更新，供下一次继续。
 * @return 本次收取的原始事件数，0 到 32。没有数据或指针为空时返回 0。可交付条数另用 oslab_input_peek() 确认。
 */
size_t oslab_input_poll(struct oslab_input *input, struct oslab_input_events *events);

/**
 * @brief 把一条原始事件放入暂存区，收到 SYN_REPORT 才发布整组更新。
 * @param[in,out] events 非空可写的队列。首次使用前清零，按原顺序连续送入同一组事件。
 * @param[in] raw 一条设备记录，类型和代码都为 0 表示本组结束。
 * @param[in] source 设备来源。1 表示键盘，2 留给指针设备。0 保留给驱动合成的记录。
 * @note 一组含结束记录最多 16 条。超长时丢弃到本组末尾，用溢出记录报告损失。
 */
void oslab_input_push(struct oslab_input_events *events,
                      struct oslab_vinput_event raw, uint16_t source);

/**
 * @brief 从队首复制放得下的完整更新，不移除记录，不等待。
 * @param[in] events 已初始化的事件队列，直到调用 oslab_input_commit() 前不能修改或再次轮询。
 * @param[out] out 至少能写入 `capacity` 条记录的数组。只读本次返回数量以内的元素。
 * @param[in] capacity 按记录计，1 到 16，每条 16 字节。传 16 要留 256 字节。
 * @return 返回复制条数。空队列、第一组装不下、指针为空或容量非法都返回 0。
 */
size_t oslab_input_peek(const struct oslab_input_events *events,
                        struct oslab_input_record *out, size_t capacity);

/**
 * @brief 成功写入用户空间后，才从队首移除已经交付的记录。
 * @param[in,out] events 刚调用 oslab_input_peek() 的同一队列。两次调用之间不能再轮询或移动队首。
 * @param[in] count 传刚才成功交付的记录数，0 到 16。0 表示不移除。
 * @return 成功返回 `true`。空指针、超过 16 或已有条数、拆开一组更新时返回 `false`，保留原队列。
 */
bool oslab_input_commit(struct oslab_input_events *events, size_t count);

#endif
