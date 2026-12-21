/** @file
 * @brief 实验十二的 GPU 接口。内核提供前两个函数，其余由课程驱动提供。
 *
 * 直接驱动 GPU 和启动显示服务都要独占同一台设备。结束一种用法再换另一种。
 */
#ifndef OSLAB_GRAPHICS_H
#define OSLAB_GRAPHICS_H
#include <stddef.h>
#include <stdint.h>

struct oslab_vgpu_dma_ops;

/**
 * @brief 查询已发现的 GPU 寄存器窗口。查询本身不独占设备，也不初始化队列。
 * @return 返回按 4 字节对齐的内核地址，没有设备时返回 `NULL`。整个 4096 字节窗口在会话期间保持映射。
 */
volatile uint32_t *oslab_gpu_mmio(void);

/**
 * @brief 借出 DMA 回调表和配套的上下文。
 * @param[out] out_context 非空可写的指针地址，接收传给各个回调的同一个上下文。该值由实现决定，使用者不解释其内部结构。
 * @return 成功返回只读回调表。尚未接入时返回 `NULL`，输出保留原值。
 * @pre 调用者保留输出位置直到返回。提供者在整个设备使用期间保证表和上下文有效，不能返回栈上临时对象。
 */
const struct oslab_vgpu_dma_ops *oslab_dma_ops(void **out_context);

/**
 * @brief 独占已经复位的 GPU，取得原始寄存器窗口，和显示服务互斥。
 * @param[out] out_mmio 非空、按 8 字节对齐的可写地址，用来存放一个寄存器窗口指针。仅成功后读取。
 * @return 成功返回 0。输出地址为空返回 `-22`，没有设备返回 `-19`，设备被占用或未复位返回 `-16`，准备失败返回 `-5`。失败不改输出。
 */
int32_t oslab_gpu_open(volatile uint32_t **out_mmio);

/**
 * @brief 归还借用的原始 GPU 端点。
 * @param[in] mmio 当前会话打开成功时取得的同一个寄存器首地址。先复位设备，再检查归还结果。
 * @return 设备状态和两条队列的 QueueReady 都为 0 时成功，返回 0。地址不符返回 `-22`，尚未复位返回 `-16`，原借用仍有效。
 */
int32_t oslab_gpu_close(volatile uint32_t *mmio);

/**
 * @brief 独占 GPU 并启动显示服务。不能同时持有原始会话。
 * @return 成功返回 0。重复启动或设备被占用返回 `-16`，无设备返回 `-19`，准备失败返回 `-5`。
 */
int32_t oslab_display_start(void);

/**
 * @brief 停止显示，确认设备复位以后才归还 DMA 资源。
 * @return 成功或原本未启动时返回 0。原始会话占用设备返回 `-16`，停止失败返回 `-5`，保留设备可能还在使用的内存。
 */
int32_t oslab_display_stop(void);

/**
 * @brief 向已启动的显示服务提交一帧。调用返回后可以复用内核缓冲区。
 * @param[in] pixels 内核中连续可读的 BGRA8888 像素，从左到右逐行紧排。先校验并复制用户数据，再传入内核副本。
 * @param[in] bytes 帧的实际字节数，必须恰好等于 `width * height * 4`，没有行间填充。
 * @param[in] width 每行 1 到 1280 个逻辑像素，含两端。
 * @param[in] height 每帧 1 到 720 行，含两端。尺寸小于 16 时驱动在设备端复制边缘像素，调用者不补边。
 * @return 成功返回 0。尺寸或长度无效返回 `-22`，内存不足返回 `-12`，未启动或设备错误返回 `-5`。
 */
int32_t oslab_display_present(const uint8_t *pixels, size_t bytes,
                              uint32_t width, uint32_t height);
#endif
