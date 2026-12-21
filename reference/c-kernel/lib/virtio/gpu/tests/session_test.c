/* 提供会话模块的直接自测：设备完成逻辑由底层驱动替身表示。 */
#include <oslab/graphics.h>
#include <oslab/virtio_gpu.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

/** @brief 模拟一页 4 KiB 的设备寄存器。用字节偏移除以 4 得到数组下标。 */
static volatile uint32_t registers[1024];
/** @brief 三个开关依次控制能否找到显卡、初始化能否成功、关机前能否安全释放。 */
static bool present_device = true, initialize_ok = true, shutdown_ok = true;
/** @brief 为真时模拟初始化失败后仍有在途访问，驱动需保留原设备记录。 */
static bool leave_failed_lease;
/** @brief 分别统计初始化、停止、提交的实际调用次数，检测上层是否重复操作底层设备。 */
static unsigned init_calls, shutdown_calls, present_calls;
/** @brief 占位操作表。本测试只验证会话管理，模拟设备不会真正调用 DMA 分配函数。 */
static const struct oslab_vgpu_dma_ops ops;
/** @brief 模拟从设备总线查找显卡。
 * @return 设备存在时返回模拟寄存器起点，缺失时返回 NULL。
 */
volatile uint32_t *oslab_gpu_mmio(void) {
    /* 让同一个会话入口依次经历设备缺失和设备出现。 */
    return present_device ? registers : NULL;
}
/** @brief 向显示会话提供测试专用的操作表。
 * @param[out] out 可写的上下文指针位置，测试时写入 NULL。
 * @return 静态占位表的地址。
 */
const struct oslab_vgpu_dma_ops *oslab_dma_ops(void **out) {
    /* 没有真实页池，因此也无需传递内核租约表。 */
    *out = NULL;
    return &ops;
}
/** @brief 模拟底层初始化并记录调用次数。
 * @param[out] gpu 用于记录寄存器指针、启动或失败状态的驱动对象。
 * @param mmio 从模拟总线取得的寄存器首地址。
 * @param dma 上层传入的操作表，本测试不分配实际页面。
 * @param context 配对的上下文，本测试不使用。
 * @return 由 initialize_ok 控制。返回 false 时还能选择是否留下未释放的租约。
 */
bool oslab_vgpu_init(struct oslab_vgpu *gpu, volatile uint32_t *mmio,
                     const struct oslab_vgpu_dma_ops *dma, void *context) {
    (void)dma;
    (void)context;
    ++init_calls;
    if (!initialize_ok) {
        /* 留下寄存器地址，通知会话层不能把这个失败当作已经清理干净。 */
        if (leave_failed_lease) {
            gpu->registers = mmio;
            gpu->failed = true;
        }
        return false;
    }
    gpu->registers = mmio;
    gpu->initialized = true;
    return true;
}
/** @brief 模拟驱动停止并更新记录。
 * @param[in,out] gpu 正在停用的设备。成功清空，失败只标记故障。
 * @return 由 shutdown_ok 控制，失败时不能假定设备已停止访问。
 */
bool oslab_vgpu_shutdown(struct oslab_vgpu *gpu) {
    ++shutdown_calls;
    /* 停止失败后旧状态还在，上层不能再把同一批资源释放一次。 */
    if (!shutdown_ok) {
        gpu->failed = true;
        return false;
    }
    memset(gpu, 0, sizeof(*gpu));
    return true;
}
/** @brief 统计通过会话检查的请求数。
 * @param gpu 上层已经启动的设备。
 * @param pixels 待显示的 BGRA 字节，本测试不读取内容。
 * @param bytes 上层已核对的有效字节数。
 * @param width 画面宽度，单位为像素。
 * @param height 画面高度，单位为像素。
 * @return 模拟设备始终接受请求，返回 true。
 */
bool oslab_vgpu_present(struct oslab_vgpu *gpu, const uint8_t *pixels, size_t bytes,
                        uint32_t width, uint32_t height) {
    (void)gpu;
    (void)pixels;
    (void)bytes;
    (void)width;
    (void)height;
    /* 只要计数增加，就能证明这帧穿过了会话层的参数检查。 */
    ++present_calls;
    return true;
}
/** @brief 轮流借出原始端点和启动显示会话，核对互斥、参数检查和重复停止。 */
static void normal(void) {
    volatile uint32_t *out = registers + 1;
    assert(oslab_display_stop() == 0);
    assert(oslab_gpu_open(NULL) == -22);
    /* 用 registers + 1 作为哨兵，失败时调用方的输出位置必须保持原样。 */
    present_device = false;
    assert(oslab_gpu_open(&out) == -19 && out == registers + 1);
    present_device = true;
    registers[0x44 / 4] = 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
    registers[0x44 / 4] = 0;
    assert(oslab_gpu_open(&out) == 0 && out == registers);
    assert(oslab_gpu_open(&out) == -16);
    assert(oslab_display_start() == -16 && init_calls == 0);
    assert(oslab_display_stop() == -16 && shutdown_calls == 0);
    assert(oslab_gpu_close(registers + 1) == -22);
    /* 模拟 DRIVER_OK 尚未清零。原始持有人归还设备前必须完成复位。 */
    registers[0x70 / 4] = 4;
    assert(oslab_gpu_close(out) == -16);
    assert(oslab_display_start() == -16);
    registers[0x70 / 4] = 0;
    assert(oslab_gpu_close(out) == 0);
    assert(oslab_gpu_close(out) == -22);
    initialize_ok = false;
    assert(oslab_display_start() == -5);
    assert(oslab_display_stop() == 0);
    initialize_ok = true;
    assert(oslab_display_start() == 0);
    /* 记下成功启动时的调用次数，重复启动应当直接被会话层拦住。 */
    const unsigned attempts = init_calls;
    assert(oslab_display_start() == -16 && init_calls == attempts);
    out = registers + 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
    /* 一个像素恰好四字节。先少传一字节，再传完整长度，只有后者能到达底层。 */
    const uint8_t pixel[4] = {0};
    assert(oslab_display_present(pixel, 3, 1, 1) == -22);
    assert(oslab_display_present(pixel, 4, 1, 1) == 0 && present_calls == 1);
    assert(oslab_display_stop() == 0 && shutdown_calls == 1);
    assert(oslab_display_stop() == 0 && shutdown_calls == 1);
    assert(oslab_display_present(pixel, 4, 1, 1) == -5);
    assert(oslab_display_start() == 0);
    assert(oslab_display_stop() == 0 && shutdown_calls == 2);
}
/** @brief 复位无法完成时，确认第二次停止不会重复清理，其他持有人也不能接管。 */
static void stop_failure(void) {
    assert(oslab_display_start() == 0);
    /* 模拟无法确认设备停用。连续两次停止都应失败，实际清理只尝试一次。 */
    shutdown_ok = false;
    assert(oslab_display_stop() == -5 && shutdown_calls == 1);
    assert(oslab_display_stop() == -5 && shutdown_calls == 1);
    assert(oslab_display_start() == -16 && init_calls == 1);
    volatile uint32_t *out = registers + 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
}
/** @brief 初始化中途失败并留下租约，检查原始端点和显示会话都不能再次借用。 */
static void start_failure(void) {
    initialize_ok = false;
    /* 让失败的启动仍占住设备，观察后续申请是否都被拒绝。 */
    leave_failed_lease = true;
    assert(oslab_display_start() == -5);
    assert(oslab_display_start() == -16 && init_calls == 1);
    assert(oslab_display_stop() == -5 && shutdown_calls == 0);
    volatile uint32_t *out = registers + 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
}
/** @brief 一次进程只走一种会话路径，使文件内的静态状态互不干扰。
 * @param argc 必须是 2，包含程序名与一个场景名。
 * @param argv 第二项为 normal、stop-failure 或 start-failure。
 * @return 通过时打印场景名并返回 0。违反预期时断言停止。
 */
int main(int argc, char **argv) {
    /* 先检查参数个数，避免在没有场景名时访问 argv 的第二项。 */
    assert(argc == 2);
    if (strcmp(argv[1], "normal") == 0)
        normal();
    else if (strcmp(argv[1], "stop-failure") == 0)
        stop_failure();
    else {
        assert(strcmp(argv[1], "start-failure") == 0);
        start_failure();
    }
    puts(argv[1]);
    return 0;
}
