/*
 * Copyright (c) 2006-2023, RT-Thread Development Team
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 * Change Logs:
 * Date           Author       Notes
 * 2021-11-11     GuEe-GUI     the first version
 * 2023-02-25     GuEe-GUI     using virtio dm
 */

/* OSLab移植：保留2D命令布局；以标准固定宽度类型替代RT设备模型类型。
 * 固定上游提交与修改范围见本库README、NOTICE。 */
/** @file
 * @brief RT-Thread 移植的 Virtio GPU 二维命令与响应的协议编号及线布局。
 */
#ifndef OSLAB_RTTHREAD_VIRTIO_GPU_PROTOCOL_H
#define OSLAB_RTTHREAD_VIRTIO_GPU_PROTOCOL_H
#include <stdint.h>

/** @brief 协议规定 flags 的位 0 请求同步完成，响应须回显 fence_id。 */
#define VIRTIO_GPU_FLAG_FENCE 1u
/** @brief Virtio GPU 格式编号 1 代表每分量八位的 B、G、R、A 顺序。 */
#define VIRTIO_GPU_FORMAT_B8G8R8A8_UNORM 1u
/** @brief GPU 协议操作码，各组的首值及后续次序由协议规定。 */
enum virtio_gpu_ctrl_type {
    /** @brief 未指定命令。 */
    VIRTIO_GPU_UNDEFINED = 0,

    /* 2d commands */
    /** @brief 读取可用扫描输出的信息。 */
    VIRTIO_GPU_CMD_GET_DISPLAY_INFO = 0x0100,
    /** @brief 创建二维资源。 */
    VIRTIO_GPU_CMD_RESOURCE_CREATE_2D,
    /** @brief 释放设备对资源的引用。 */
    VIRTIO_GPU_CMD_RESOURCE_UNREF,
    /** @brief 选择输出扫描的资源和矩形。 */
    VIRTIO_GPU_CMD_SET_SCANOUT,
    /** @brief 刷新资源矩形。 */
    VIRTIO_GPU_CMD_RESOURCE_FLUSH,
    /** @brief 把二维 backing 上传至宿主资源。 */
    VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D,
    /** @brief 为资源绑定 guest 内存条目。 */
    VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING,
    /** @brief 从资源分离 backing。 */
    VIRTIO_GPU_CMD_RESOURCE_DETACH_BACKING,
    /** @brief 查询能力集大小和版本。 */
    VIRTIO_GPU_CMD_GET_CAPSET_INFO,
    /** @brief 按编号和版本取得能力集。 */
    VIRTIO_GPU_CMD_GET_CAPSET,
    /** @brief 读取输出 EDID。 */
    VIRTIO_GPU_CMD_GET_EDID,
    /** @brief 为资源分配 UUID。 */
    VIRTIO_GPU_CMD_RESOURCE_ASSIGN_UUID,
    /** @brief 创建 blob 资源。 */
    VIRTIO_GPU_CMD_RESOURCE_CREATE_BLOB,
    /** @brief 把 blob 资源绑定到扫描输出。 */
    VIRTIO_GPU_CMD_SET_SCANOUT_BLOB,

    /* 3d commands */
    /** @brief 创建三维渲染上下文。 */
    VIRTIO_GPU_CMD_CTX_CREATE = 0x0200,
    /** @brief 销毁三维渲染上下文。 */
    VIRTIO_GPU_CMD_CTX_DESTROY,
    /** @brief 将资源附加到指定上下文。 */
    VIRTIO_GPU_CMD_CTX_ATTACH_RESOURCE,
    /** @brief 从上下文分离资源。 */
    VIRTIO_GPU_CMD_CTX_DETACH_RESOURCE,
    /** @brief 创建三维资源。 */
    VIRTIO_GPU_CMD_RESOURCE_CREATE_3D,
    /** @brief 将三维资源数据传入宿主。 */
    VIRTIO_GPU_CMD_TRANSFER_TO_HOST_3D,
    /** @brief 将三维资源数据从宿主取回。 */
    VIRTIO_GPU_CMD_TRANSFER_FROM_HOST_3D,
    /** @brief 提交三维命令流。 */
    VIRTIO_GPU_CMD_SUBMIT_3D,
    /** @brief 映射 blob 资源。 */
    VIRTIO_GPU_CMD_RESOURCE_MAP_BLOB,
    /** @brief 撤销 blob 映射。 */
    VIRTIO_GPU_CMD_RESOURCE_UNMAP_BLOB,

    /* cursor commands */
    /** @brief 更新光标图像和位置。 */
    VIRTIO_GPU_CMD_UPDATE_CURSOR = 0x0300,
    /** @brief 移动光标而不替换图像。 */
    VIRTIO_GPU_CMD_MOVE_CURSOR,

    /* success responses */
    /** @brief 请求成功且没有额外载荷。 */
    VIRTIO_GPU_RESP_OK_NODATA = 0x1100,
    /** @brief 返回可用输出的信息。 */
    VIRTIO_GPU_RESP_OK_DISPLAY_INFO,
    /** @brief 返回能力集信息。 */
    VIRTIO_GPU_RESP_OK_CAPSET_INFO,
    /** @brief 返回能力集内容。 */
    VIRTIO_GPU_RESP_OK_CAPSET,
    /** @brief 返回输出 EDID 数据。 */
    VIRTIO_GPU_RESP_OK_EDID,
    /** @brief 返回资源对应 UUID。 */
    VIRTIO_GPU_RESP_OK_RESOURCE_UUID,
    /** @brief 返回 blob 的映射信息。 */
    VIRTIO_GPU_RESP_OK_MAP_INFO,

    /* error responses */
    /** @brief 设备报告未分类的错误。 */
    VIRTIO_GPU_RESP_ERR_UNSPEC = 0x1200,
    /** @brief 设备报告内存不足。 */
    VIRTIO_GPU_RESP_ERR_OUT_OF_MEMORY,
    /** @brief 请求含无效扫描输出编号。 */
    VIRTIO_GPU_RESP_ERR_INVALID_SCANOUT_ID,
    /** @brief 请求含无效资源编号。 */
    VIRTIO_GPU_RESP_ERR_INVALID_RESOURCE_ID,
    /** @brief 请求含无效上下文编号。 */
    VIRTIO_GPU_RESP_ERR_INVALID_CONTEXT_ID,
    /** @brief 请求含不合法参数。 */
    VIRTIO_GPU_RESP_ERR_INVALID_PARAMETER,
};

/** @brief 每个请求与响应的公共 24 字节头。 */
struct virtio_gpu_ctrl_hdr {
    /*
     * specifies the type of the driver request (VIRTIO_GPU_CMD_*) or
     * device response (VIRTIO_GPU_RESP_*).
     */
    /** @brief 命令或响应类型，取自 virtio_gpu_ctrl_type。 */
    uint32_t type;
    /*
     * request / response flags.
     */
    /** @brief 请求与响应的标志位。 */
    uint32_t flags;
    /*
     * If the driver sets the VIRTIO_GPU_FLAG_FENCE bit
     * in the request flags field the device MUST:
     *  set VIRTIO_GPU_FLAG_FENCE bit in the response,
     *  copy the content of the fence_id field from the request to the response,
     *  and send the response only after command processing is complete.
     */
    /** @brief 调用方指定的完成标识，设备完成后回显。 */
    uint64_t fence_id;
    /*
     * Rendering context (used in 3D mode only).
     */
    /** @brief 三维渲染上下文编号，二维路径填零。 */
    uint32_t ctx_id;
    /*
     * If VIRTIO_GPU_F_CONTEXT_INIT is supported,
     * then the driver MAY set VIRTIO_GPU_FLAG_INFO_RING_IDX bit
     * in the request flags. In that case:
     *  ring_idx indicates the value of a context-specific ring index.
     *      The minimum value is 0 and maximum value is 63 (inclusive).
     *  If VIRTIO_GPU_FLAG_FENCE is set, fence_id acts as a sequence number
     *      on the synchronization timeline defined by ctx_idx and the ring index.
     *  If VIRTIO_GPU_FLAG_FENCE is set and when the command associated
     *      with fence_id is complete, the device MUST send a response for
     *      all outstanding commands with a sequence number less than or
     *      equal to fence_id on the same synchronization timeline.
     */
    /** @brief 支持上下文时间线时选定其环编号。 */
    uint8_t ring_idx;
    /** @brief 保留的填充字节。请求初始化为零以保持协议布局。 */
    uint8_t padding[3];
};

/** @brief 像素坐标矩形，x 与 y 表示左上角。 */
struct virtio_gpu_rect {
    /** @brief 矩形左边界的像素坐标。 */
    uint32_t x;
    /** @brief 矩形上边界的像素坐标。 */
    uint32_t y;
    /** @brief 像素宽度。 */
    uint32_t width;
    /** @brief 像素高度。 */
    uint32_t height;
};

/* VIRTIO_GPU_CMD_RESOURCE_UNREF */
/** @brief 删除指定资源引用的请求布局。 */
struct virtio_gpu_resource_unref {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
    /** @brief 保留的填充字节。请求初始化为零以保持协议布局。 */
    uint32_t padding;
};

/* VIRTIO_GPU_CMD_RESOURCE_CREATE_2D: create a 2d resource with a format */
/** @brief 创建指定宽高与格式的二维资源。 */
struct virtio_gpu_resource_create_2d {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
    /** @brief 设备端资源采用的像素编码。 */
    uint32_t format;
    /** @brief 像素宽度。 */
    uint32_t width;
    /** @brief 像素高度。 */
    uint32_t height;
};

/* VIRTIO_GPU_CMD_SET_SCANOUT */
/** @brief 把给定资源的矩形区域接到指定输出。 */
struct virtio_gpu_set_scanout {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本次操作涉及的像素矩形。 */
    struct virtio_gpu_rect r;
    /** @brief 目标扫描输出编号，本驱动使用 0。 */
    uint32_t scanout_id;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
};

/* VIRTIO_GPU_CMD_RESOURCE_FLUSH */
/** @brief 把给定资源上的矩形区域刷新到设备输出。 */
struct virtio_gpu_resource_flush {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本次操作涉及的像素矩形。 */
    struct virtio_gpu_rect r;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
    /** @brief 保留的填充字节。请求初始化为零以保持协议布局。 */
    uint32_t padding;
};

/* VIRTIO_GPU_CMD_TRANSFER_TO_HOST_2D: simple transfer to_host */
/** @brief 把 backing 中指定偏移的像素上传至二维资源。 */
struct virtio_gpu_transfer_to_host_2d {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本次操作涉及的像素矩形。 */
    struct virtio_gpu_rect r;
    /** @brief 从 backing 起点到传输数据的字节偏移。 */
    uint64_t offset;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
    /** @brief 保留的填充字节。请求初始化为零以保持协议布局。 */
    uint32_t padding;
};

/** @brief 描述一段设备可访问的后备存储。 */
struct virtio_gpu_mem_entry {
    /** @brief 连续内存段在设备地址空间中的起点。 */
    uint64_t addr;
    /** @brief 该内存段的字节长度。 */
    uint32_t length;
    /** @brief 保留的填充字节。请求初始化为零以保持协议布局。 */
    uint32_t padding;
};

/* VIRTIO_GPU_CMD_RESOURCE_ATTACH_BACKING */
/** @brief 绑定内存的请求头，后接 nr_entries 条内存描述。 */
struct virtio_gpu_resource_attach_backing {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
    /** @brief 紧随请求头的内存段条目数。 */
    uint32_t nr_entries;
};

/* VIRTIO_GPU_CMD_RESOURCE_DETACH_BACKING */
/** @brief 从指定资源解除其后备内存关联。 */
struct virtio_gpu_resource_detach_backing {
    /** @brief 所有 GPU 命令共用的协议头。 */
    struct virtio_gpu_ctrl_hdr hdr;
    /** @brief 本条命令所操作的设备端资源编号。 */
    uint32_t resource_id;
    /** @brief 保留的填充字节。请求初始化为零以保持协议布局。 */
    uint32_t padding;
};

#endif
