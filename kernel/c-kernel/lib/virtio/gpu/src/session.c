/* 单GPU会话由框架统一持有；学生只提供MMIO与DMA接缝。
 * 本课程单hart同步调用，不在会话操作中切换任务。 */
/** @file
 * @brief 固定平台 GPU 原始会话与显示会话的独占管理。
 */
#include <oslab/graphics.h>
#include <oslab/virtio_gpu.h>

/** @brief 显示会话持有的唯一驱动实例，保存队列与帧的 DMA 租约。 */
static struct oslab_vgpu display_gpu;
/** @brief 原始会话借出的寄存器窗口，空指针表示没有原始会话。 */
static volatile uint32_t *raw_endpoint;
/** @brief display_active 记录显示已启动，stop_failed 记录仍须保留的失败设备状态。 */
static bool display_active, stop_failed;

/* 空框架仍可构建；内核提供同名强定义后使用自己的设备发现和映射。 */
/** @brief 返回内核映射的 GPU 基址。框架弱实现用空指针表示没有设备。
 * @return 设备基址，弱实现返回空指针。
 */
__attribute__((weak)) volatile uint32_t *oslab_gpu_mmio(void) {
    return NULL;
}

/** @brief 检查 registers 指向的设备及两个队列是否均已完成复位。
 * @param registers 已正确映射的 32 位 MMIO 设备窗口。
 * @return 状态及两条队列均已归零时为真。
 */
static bool reset_complete(volatile uint32_t *registers) {
    /* 状态寄存器字节偏移 0x70，除以 4 转成 32 位数组下标。 */
    if (registers == NULL || registers[0x70 / 4] != 0)
        return false;
    /* queue 依次选择控制队列 0 和光标队列 1。 */
    for (uint32_t queue = 0; queue < 2; ++queue) {
        registers[0x30 / 4] = queue;
        /* 0x30 选择队列，0x44 是所选队列的 Ready。非零说明设备仍在使用它。 */
        if (registers[0x44 / 4] != 0)
            return false;
    }
    return true;
}

/* 借出原始 MMIO 端点，成功填入 out_mmio 并返回零。
 * 参数 out_mmio 用于接收已借出端点的有效输出位置。
 * 返回值：成功返回零。输出位置无效、设备缺失或忙时返回相应负 errno。
 */
int32_t oslab_gpu_open(volatile uint32_t **out_mmio) {
    /* -22 是 EINVAL，调用者必须提供输出位置。 */
    if (out_mmio == NULL)
        return -22;
    /* -16 是 EBUSY，已有持有人或未安全停止时保留原会话。 */
    if (raw_endpoint != NULL || display_active || stop_failed)
        return -16;
    /* registers 来自内核设备发现。空指针对应 -19，即 ENODEV。 */
    volatile uint32_t *registers = oslab_gpu_mmio();
    if (registers == NULL)
        return -19;
    /* 即使软件记录空闲，也要确认设备不再执行旧请求。 */
    if (!reset_complete(registers))
        return -16;
    raw_endpoint = registers;
    *out_mmio = registers;
    return 0;
}

/* 核对 mmio 确属当前原始持有人，复位完成才归还端点。
 * 参数 mmio 先前成功打开原始会话所得的寄存器指针。
 * 返回值：成功返回零，句柄无效或设备仍忙时返回负 errno。
 */
int32_t oslab_gpu_close(volatile uint32_t *mmio) {
    /* 未借出或句柄不符时返回 EINVAL，原持有关系保持。 */
    if (raw_endpoint == NULL || mmio != raw_endpoint)
        return -22;
    /* raw调用者负责停止自己的驱动；确认后才允许display接管端点。 */
    if (!reset_complete(mmio))
        return -16;
    raw_endpoint = NULL;
    return 0;
}

/** @brief 独占端点建立显示会话。成功返回零，初始化失败返回负 errno。
 * @return 成功为零。设备缺失、忙或初始化失败时返回负 errno。
 */
int32_t oslab_display_start(void) {
    /* 另一会话占用或保留失败状态时返回 EBUSY。 */
    if (raw_endpoint != NULL || display_active || stop_failed)
        return -16;
    /* registers 指向内核发现的设备，未发现返回 ENODEV。 */
    volatile uint32_t *registers = oslab_gpu_mmio();
    if (registers == NULL)
        return -19;
    /* 硬件复位尚未完成，暂时不能接管。 */
    if (!reset_complete(registers))
        return -16;
    /* ops 和 context 配对，分别提供内核 DMA 回调及这些回调的状态。 */
    void *context = NULL;
    const struct oslab_vgpu_dma_ops *ops = oslab_dma_ops(&context);
    if (!oslab_vgpu_init(&display_gpu, registers, ops, context)) {
        /* 初始化失败也可能留下设备借用，不能用下一次init覆盖这些句柄。
         * 底层已安全复位并回收时会清空registers，允许以后重新启动。 */
        stop_failed = display_gpu.registers != NULL;
        return -5;
    }
    display_active = true;
    return 0;
}

/** @brief 停止显示会话并回收资源。空闲时可重复调用。
 * @return 已经空闲或成功停止返回零，忙或未能安全停止返回负 errno。
 */
int32_t oslab_display_stop(void) {
    /* 原始端点只能由原始持有人归还，返回 EBUSY。 */
    if (raw_endpoint != NULL)
        return -16;
    /* 已知停止失败时保留租约并返回 EIO，避免设备使用已释放页。 */
    if (stop_failed)
        return -5;
    /* 空闲表示已经达到停止状态，直接成功。 */
    if (!display_active)
        return 0;
    /* 不能确认已停止时锁住这个失败状态。 */
    if (!oslab_vgpu_shutdown(&display_gpu)) {
        stop_failed = true;
        return -5;
    }
    display_active = false;
    return 0;
}

/* 将 pixels 的紧密 BGRA 数据提交到活动的显示会话。
 * 参数 pixels 待提交的紧密 BGRA 像素。
 * 参数 bytes 本次访问的字节数。
 * 参数 width 输入图像的像素宽度。
 * 参数 height 输入图像的像素高度。
 * 返回值：成功为零，参数、设备或分配错误以负 errno 表示。
 */
int32_t oslab_display_present(const uint8_t *pixels, size_t bytes,
                              uint32_t width, uint32_t height) {
    /* bytes 必须恰好容纳 width 乘 height 个四字节像素，参数不符返回 EINVAL。 */
    if (pixels == NULL || width == 0 || width > OSLAB_VGPU_MAX_WIDTH ||
        height == 0 || height > OSLAB_VGPU_MAX_HEIGHT ||
        bytes != (size_t)width * (size_t)height * 4u)
        return -22;
    /* 会话或设备状态不能支持提交时返回 EIO。 */
    if (!display_active || stop_failed || display_gpu.failed)
        return -5;
    /* 底层设备失败为 EIO，仍可用但无法准备此帧时为 ENOMEM。 */
    if (!oslab_vgpu_present(&display_gpu, pixels, bytes, width, height))
        return display_gpu.failed ? -5 : -12;
    return 0;
}
