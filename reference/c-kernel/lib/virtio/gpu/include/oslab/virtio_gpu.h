/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 课程二维 GPU 驱动与内核 DMA 适配接口。
 *
 * 内核发现设备、映射寄存器并管理物理页。驱动负责协商、组装协议消息和更新画面。
 * 一次 DMA 分配叫作一份租约。CPU 用高半区指针读写，设备用客体物理地址（GPA）访问。
 * 一份租约可多次借给设备，每次成功的 pin 都要在设备结束访问后配对一次 unpin。
 * 直到最终 release 之前，内核始终保留该分配。平台回调还要保证 CPU 与设备之间的数据可见性。
 */
#ifndef OSLAB_VIRTIO_GPU_H
#define OSLAB_VIRTIO_GPU_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** @brief 课程显示 ABI 的最大帧宽，1280 个 BGRA 像素。 */
#define OSLAB_VGPU_MAX_WIDTH 1280u
/** @brief 课程显示 ABI 的最大帧高，720 行。 */
#define OSLAB_VGPU_MAX_HEIGHT 720u

/** @brief 同时标识 CPU 视图、设备地址及所有权的 DMA 租约。 */
struct oslab_vgpu_lease {
    /** @brief 不透明的内核所有者标识，空表示尚未持有租约。 */
    void *owner;
    /** @brief 本次分配的标识，只能由内核解释。即使新分配复用同一页，也不能沿用旧标识。 */
    void *cookie;
    /** @brief CPU 可用的内核虚拟起点。交给设备的地址须由 gpa 回调另行取得。 */
    void *cpu;
    /** @brief 从起点算起允许访问的字节数，不包括为了凑整页而多分配的尾部。 */
    size_t bytes;
    /** @brief 设备用的客体物理基址，与 cpu 指向同一段内存，数值可以不同。 */
    uint64_t gpa;
};

/** @brief 由内核提供、在会话使用期间保持有效的 GPU 内存与等待回调。 */
struct oslab_vgpu_dma_ops {
    /**
     * @brief 申请一段设备可连续寻址的 DMA 内存，供队列、命令页或像素使用。
     * @param context 与本组回调配套的内核分配器状态。
     * @param bytes 实际需要的正字节数，不按整页扩大可用范围。
     * @param alignment 起点的字节对齐要求，本驱动传入 4096。
     * @param out_lease 成功时接收租约，负责保存到释放完毕。
     * @return 成功返回 true。无法分配时返回 false，不能把无效地址交给设备。
     */
    bool (*allocate)(void *context, size_t bytes, size_t alignment,
                     struct oslab_vgpu_lease *out_lease);
    /**
     * @brief 开始一次设备借用，期间不得释放这段内存或挪动租约。
     * @param context 分配这份租约时使用的内核状态。
     * @param lease 尚未借出的有效租约。
     * @return 设备可以使用该段内存时返回 true。失败返回 false，不得发布描述符。
     */
    bool (*pin)(void *context, struct oslab_vgpu_lease *lease);
    /**
     * @brief 结束一次成功的 pin，让 CPU 能够重新使用设备已归还的内存。
     * @param context 与 pin 相同的内核状态。
     * @param lease 已经收到完成通知或确认设备复位的租约，结束借用后仍由驱动持有。
     */
    void (*unpin)(void *context, struct oslab_vgpu_lease *lease);
    /**
     * @brief 查询一个完整子区间的设备起点，不能用 CPU 指针代替。
     * @param context 管理该租约的内核状态。
     * @param lease 仍有效的租约，查询不改变归属。
     * @param offset 从租约起点算起的字节偏移。
     * @param bytes 子区间的正字节数，不能超过租约剩余长度。
     * @param out_gpa 成功时接收该子区间第一个字节的客体物理地址。
     * @return 租约和整个范围都有效时返回 true，否则返回 false。
     */
    bool (*gpa)(void *context, const struct oslab_vgpu_lease *lease,
                size_t offset, size_t bytes, uint64_t *out_gpa);
    /**
     * @brief 把设备不再使用的一整份租约还给分配器。
     * @param context 持有原始分配记录的内核状态。
     * @param lease 已结束全部借用的租约，成功后不可沿用其中的地址。
     * @return 归还成功返回 true。失败返回 false，驱动须保留尚未回收的记录。
     */
    bool (*release)(void *context, struct oslab_vgpu_lease *lease);
    /**
     * @brief 轮询设备进度时提供一次短暂等待，返回后还要重新读取状态。
     * @param context 会话对应的内核状态。回调期间不可重入显示操作或带着共享借用切换任务。
     */
    void (*yield)(void *context);
};

/** @brief 分离环的内部布局，其具体字段由驱动管理。 */
struct oslab_vgpu_queue;

/** @brief 一台 GPU 会话持有的寄存器、队列、帧和生命周期状态。 */
struct oslab_vgpu {
    /** @brief 本会话已映射的 32 位 MMIO 寄存器窗口。 */
    volatile uint32_t *registers;
    /** @brief 当前内核 DMA 回调表的副本。 */
    struct oslab_vgpu_dma_ops dma;
    /** @brief 与 dma 各回调配对的内核状态指针。 */
    void *dma_context;
    /** @brief 控制队列描述符与环的底层分配。 */
    struct oslab_vgpu_lease control_queue_lease;
    /** @brief 光标队列描述符与环的底层分配。 */
    struct oslab_vgpu_lease cursor_queue_lease;
    /** @brief 设备收发一次请求、响应所用的共享页。 */
    struct oslab_vgpu_lease command_lease;
    /** @brief 当前设备资源绑定的像素后备存储。 */
    struct oslab_vgpu_lease frame_lease;
    /** @brief 首帧或变更尺寸时暂存新图。切换失败时保留新旧两份租约，等设备复位后回收。 */
    struct oslab_vgpu_lease pending_lease;
    /** @brief 控制队列的 CPU 视图，用于发布、回收命令。 */
    struct oslab_vgpu_queue *control_queue;
    /** @brief 光标队列的 CPU 视图。 */
    struct oslab_vgpu_queue *cursor_queue;
    /** @brief 当前资源的实际显示宽度，按像素计，包含为满足最小宽度而补的列。 */
    uint32_t width;
    /** @brief 当前资源的实际显示高度，按行计，包含为满足最小高度而补的行。 */
    uint32_t height;
    /** @brief 当前设备端二维资源编号。首帧前为 0，换图时在 1 和 2 之间轮换。 */
    uint32_t resource_id;
    /** @brief 下一条同步控制命令要求设备原样回显的序号。 */
    uint64_t next_fence;
    /** @brief 控制队列是否已经 pin 且尚未 unpin，即使初始化中途失败也要记录。 */
    bool control_queue_pinned;
    /** @brief 光标队列是否还需配对一次 unpin，复位前保持队列页有效。 */
    bool cursor_queue_pinned;
    /** @brief 命令/响应区是否仍处于设备借用中。 */
    bool command_pinned;
    /** @brief 当前帧租约是否固定在设备可访问的页上。 */
    bool frame_pinned;
    /** @brief 候选帧租约是否仍持有其设备借用。 */
    bool pending_pinned;
    /** @brief 设备已完成初始化。提交前还须确认 failed 为假。 */
    bool initialized;
    /** @brief 控制和光标两个队列均已成功建立时为真。 */
    bool queues_ready;
    /** @brief 协议或回收失败时置位，阻止继续正常提交。 */
    bool failed;
};

/**
 * @brief 协商设备特性并初始化显示队列。
 * @param[in,out] gpu 本次会话独占的可写状态，首次使用前清零，成功停止前一直有效。
 * @param[in,out] registers 已映射的 Virtio-MMIO v2 窗口，按 4 字节对齐。先核对 `DeviceID` 为 GPU，使用期间独占映射的 4096 字节。
 * @param[in] dma 驱动需要的 DMA 回调表，整个会话期间一直有效。
 * @param[in,out] context 交给各个回调的内核上下文，须与这张表配套。
 * @return 设备接受特性并完成两条队列的设置时返回 `true`，可连续提交多帧。返回 `false` 时先确认设备不再访问内存，才能回收资源。
 */
bool oslab_vgpu_init(struct oslab_vgpu *gpu, volatile uint32_t *registers,
                     const struct oslab_vgpu_dma_ops *dma, void *context);
/**
 * @brief 把紧排的 BGRA 图像复制到私有 DMA 内存，上传并等待设备确认。
 * @param[in,out] gpu 已成功初始化且未失败的会话。
 * @param[in] bgra 调用期间可读的像素缓冲。返回后可以复用，驱动不会保留这个指针。同尺寸的帧复用驱动内的资源。
 * @param[in] byte_len 严格等于 `width * height * 4`，不含行间填充。
 * @param[in] width 原图每行 1 到 1280 个像素。少于 16 列时由驱动重复最后一列。
 * @param[in] height 原图 1 到 720 行。少于 16 行时由驱动重复最后一行。
 * @return 设备确认完成本帧更新时返回 `true`，参数无效、分配失败或设备出错时返回 `false`。
 */
bool oslab_vgpu_present(struct oslab_vgpu *gpu, const uint8_t *bgra,
                        size_t byte_len, uint32_t width, uint32_t height);
/**
 * @brief 请求复位，确认设备状态归零后回收租约。成功关闭后可重新初始化。
 * @param[in,out] gpu 原会话状态，保留设备映射和回调上下文直到复位与回收结束。
 * @return 设备确认复位且租约均已收回时返回 `true`。超时或仍有租约时返回 `false`，保留设备可能使用的内存。
 */
bool oslab_vgpu_shutdown(struct oslab_vgpu *gpu);

#endif
