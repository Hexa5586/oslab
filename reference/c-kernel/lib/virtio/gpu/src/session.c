/** @file
 * @brief 同一台 GPU 只能交给原始驱动或显示服务中的一个。
 *
 * 课程平台只有一个 hart，会话操作同步执行，中间不切换任务。借出时先检查软件记录，
 * 再核对设备和两条队列的复位状态。停止后如果无法证明设备已经放弃 DMA 访问，
 * 即使没有新的画面要提交，也要保留旧会话，不允许后续调用者接管。
 */
#include <oslab/graphics.h>
#include <oslab/virtio_gpu.h>

/** @brief 显示会话持有的唯一驱动实例，保存队列与帧的 DMA 租约。 */
static struct oslab_vgpu display_gpu;
/** @brief 原始会话借出的寄存器窗口，空指针表示没有原始会话。 */
static volatile uint32_t *raw_endpoint;
static bool display_active,  /**< 显示已启动。只有关闭成功才清零。 */
    stop_failed;            /**< 复位或资源回收未能确认，阻止后续会话覆盖现有租约。 */

/* 默认实现允许框架独立构建。内核提供同名强定义后，链接器采用内核自己的发现和映射逻辑。 */
/** @brief 查询 GPU 的内核寄存器窗口，本函数不取得设备使用权。
 * @return 在当前根下可用的窗口基址。框架的弱实现始终返回 NULL 表示未发现设备。
 */
__attribute__((weak)) volatile uint32_t *oslab_gpu_mmio(void) {
    /* 接入平台探测后，链接器会选用平台提供的同名强定义。 */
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

/**
 * @brief 把已复位的 GPU 寄存器窗口独占借给原始驱动，不启动显示服务。
 * @param out_mmio 可写且对齐的内核指针变量地址。成功写入后要用该窗口原址归还。
 * @return 成功返回 0。输出为空返回 -22，未发现设备返回 -19，占用或未复位返回 -16。失败不改输出。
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

/**
 * @brief 确认设备已由原始驱动复位，然后结束它对寄存器窗口的独占。
 * @param mmio 本次 oslab_gpu_open 返回的原指针，须保持映射有效直至成功归还。
 * @return 成功返回 0。不是当前借出的地址返回 -22，尚未复位返回 -16。失败后原会话仍持有窗口。
 */
int32_t oslab_gpu_close(volatile uint32_t *mmio) {
    /* 未借出或句柄不符时返回 EINVAL，原持有关系保持。 */
    if (raw_endpoint == NULL || mmio != raw_endpoint)
        return -22;
    /* 只检查原始调用者是否已经停止设备，不能代它复位或直接交给显示服务。 */
    if (!reset_complete(mmio))
        return -16;
    raw_endpoint = NULL;
    return 0;
}

/**
 * @brief 独占 GPU，接入内核给出的 DMA 回调表并建立两条设备队列。
 * @return 成功返回 0。端点忙返回 -16，无设备返回 -19，初始化失败返回 -5。成功后应调用 oslab_display_stop。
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
        /* 初始化失败也可能留下设备借用，不能用下一次初始化覆盖这些句柄。
         * 底层已安全复位并回收时会清空 registers，允许以后重新启动。 */
        stop_failed = display_gpu.registers != NULL;
        return -5;
    }
    display_active = true;
    return 0;
}

/**
 * @brief 停止显示服务，设备确认复位后才能把页还给内核。
 * @return 成功或已空闲返回 0。原始会话占用返回 -16，停止失败返回 -5 并保留可能仍被访问的页。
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

/**
 * @brief 把内核里的一幅完整 BGRA 图像交给已启动的显示服务，同步等待更新结果。
 * @param pixels 每像素依次含 B、G、R、A 四个字节。调用期间保持可读，返回后可复用缓冲区。
 * @param bytes 精确等于 width 乘 height 再乘 4，行间没有额外填充。
 * @param width 每行 1 到 1280 个像素。
 * @param height 每帧 1 到 720 行。
 * @return 成功返回 0。参数不合法返回 -22，设备未就绪或协议失败返回 -5，无法准备帧且会话仍可用返回 -12。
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
