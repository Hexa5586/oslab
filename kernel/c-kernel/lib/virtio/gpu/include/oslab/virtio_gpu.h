/* SPDX-License-Identifier: MIT */
/* 已提供的 Virtio-MMIO v2 GPU 驱动接口。学生接入设备发现、MMIO映射与
 * DMA 内存回调后，驱动负责协议协商、队列提交和连续显示；它不替学生
 * 实现页分配、地址翻译或 DMA 生命周期管理。 */
/** @file
 * @brief 课程二维 GPU 驱动与内核 DMA 适配接口。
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

/* DMA 租约把 CPU 指针与设备使用的 GPA 联系起来。owner/cookie 由
 * 内核适配层解释，bytes 界定可访问范围；不能把 cpu 直接强转成设备地址。 */
/** @brief 同时标识 CPU 视图、设备地址及所有权的 DMA 租约。 */
struct oslab_vgpu_lease {
    /** @brief 不透明的内核所有者标识，空表示尚未持有租约。 */
    void *owner;
    /** @brief 用来查找本次实际分配记录的不透明标识。 */
    void *cookie;
    /** @brief 内核访问该租约的 CPU 虚拟地址。 */
    void *cpu;
    /** @brief 从起点算起允许访问的字节数。 */
    size_t bytes;
    /** @brief 设备使用的 guest 物理基址。 */
    uint64_t gpa;
};

/* HAL 回调由内核提供：allocate/release 管理内存，pin/unpin 保护设备
 * 使用中的租约，gpa 验证并翻译租约内的子区间，yield 提供轮询等待提示。
 * 回调可作短暂停顿；任务切换由内核在锁与共享借用已结束的安全边界安排。
 * 当前驱动没有独立 cache-sync 回调，适配层应满足课程平台的 DMA 可见性约定。 */
/** @brief 由内核提供、在会话使用期间保持有效的 GPU 内存与等待回调。 */
struct oslab_vgpu_dma_ops {
    /** @brief 在 context 对应分配器上按 alignment 对齐申请 bytes 字节，成功填写 out_lease。 */
    bool (*allocate)(void *context, size_t bytes, size_t alignment,
                     struct oslab_vgpu_lease *out_lease);
    /** @brief 开始一次设备借用，在它结束之前保持页与映射有效。 */
    bool (*pin)(void *context, struct oslab_vgpu_lease *lease);
    /** @brief 与成功的 pin 配对，设备停止访问后解除这次借用。 */
    void (*unpin)(void *context, struct oslab_vgpu_lease *lease);
    /** @brief 验证从 offset 起的 bytes 字节均属于该租约，成功写入设备地址 out_gpa。 */
    bool (*gpa)(void *context, const struct oslab_vgpu_lease *lease,
                size_t offset, size_t bytes, uint64_t *out_gpa);
    /** @brief 归还已结束设备访问的租约，返回是否成功。 */
    bool (*release)(void *context, struct oslab_vgpu_lease *lease);
    /** @brief 等待设备进度时执行一次平台轮询提示。 */
    void (*yield)(void *context);
};

/** @brief 分离环的内部布局，其具体字段由驱动管理。 */
struct oslab_vgpu_queue;

/* 每个设备的状态：队列/命令/帧各持有独立租约，*_pinned 标记设备
 * 仍可能访问的内存，failed 表示本次设备会话不可继续正常提交。 */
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
    /* 尺寸变化时先准备候选；设备失败后两份租约均保留到复位。 */
    /** @brief 首帧或更改尺寸时使用的候选后备存储。 */
    struct oslab_vgpu_lease pending_lease;
    /** @brief 控制队列的 CPU 视图，用于发布、回收命令。 */
    struct oslab_vgpu_queue *control_queue;
    /** @brief 光标队列的 CPU 视图。 */
    struct oslab_vgpu_queue *cursor_queue;
    /** @brief 当前已提交帧的宽度，以像素计。 */
    uint32_t width;
    /** @brief 当前已提交帧的高度，以像素计。 */
    uint32_t height;
    /** @brief 设备端当前二维资源的非零编号。 */
    uint32_t resource_id;
    /** @brief 下一条同步控制命令要求设备原样回显的序号。 */
    uint64_t next_fence;
    /** @brief 控制队列是否尚有未配对的 pin。 */
    bool control_queue_pinned;
    /** @brief 光标队列是否尚有未配对的 pin。 */
    bool cursor_queue_pinned;
    /** @brief 命令/响应区是否仍处于设备借用中。 */
    bool command_pinned;
    /** @brief 当前帧租约是否固定在设备可访问的页上。 */
    bool frame_pinned;
    /** @brief 候选帧租约是否仍持有其设备借用。 */
    bool pending_pinned;
    /** @brief 驱动协商成功、可以提交帧时为真。 */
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
