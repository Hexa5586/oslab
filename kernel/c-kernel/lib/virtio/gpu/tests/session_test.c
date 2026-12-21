/* 提供会话模块的直接自测：设备完成逻辑由底层驱动替身表示。 */
#include <oslab/graphics.h>
#include <oslab/virtio_gpu.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>

static volatile uint32_t registers[1024];
static bool present_device = true, initialize_ok = true, shutdown_ok = true;
static bool leave_failed_lease;
static unsigned init_calls, shutdown_calls, present_calls;
static const struct oslab_vgpu_dma_ops ops;
volatile uint32_t *oslab_gpu_mmio(void) {
    return present_device ? registers : NULL;
}
const struct oslab_vgpu_dma_ops *oslab_dma_ops(void **out) {
    *out = NULL;
    return &ops;
}
bool oslab_vgpu_init(struct oslab_vgpu *gpu, volatile uint32_t *mmio,
                     const struct oslab_vgpu_dma_ops *dma, void *context) {
    (void)dma;
    (void)context;
    ++init_calls;
    if (!initialize_ok) {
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
bool oslab_vgpu_shutdown(struct oslab_vgpu *gpu) {
    ++shutdown_calls;
    if (!shutdown_ok) {
        gpu->failed = true;
        return false;
    }
    memset(gpu, 0, sizeof(*gpu));
    return true;
}
bool oslab_vgpu_present(struct oslab_vgpu *gpu, const uint8_t *pixels, size_t bytes,
                        uint32_t width, uint32_t height) {
    (void)gpu;
    (void)pixels;
    (void)bytes;
    (void)width;
    (void)height;
    ++present_calls;
    return true;
}
static void normal(void) {
    volatile uint32_t *out = registers + 1;
    assert(oslab_display_stop() == 0);
    assert(oslab_gpu_open(NULL) == -22);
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
    const unsigned attempts = init_calls;
    assert(oslab_display_start() == -16 && init_calls == attempts);
    out = registers + 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
    const uint8_t pixel[4] = {0};
    assert(oslab_display_present(pixel, 3, 1, 1) == -22);
    assert(oslab_display_present(pixel, 4, 1, 1) == 0 && present_calls == 1);
    assert(oslab_display_stop() == 0 && shutdown_calls == 1);
    assert(oslab_display_stop() == 0 && shutdown_calls == 1);
    assert(oslab_display_present(pixel, 4, 1, 1) == -5);
    assert(oslab_display_start() == 0);
    assert(oslab_display_stop() == 0 && shutdown_calls == 2);
}
static void stop_failure(void) {
    assert(oslab_display_start() == 0);
    shutdown_ok = false;
    assert(oslab_display_stop() == -5 && shutdown_calls == 1);
    assert(oslab_display_stop() == -5 && shutdown_calls == 1);
    assert(oslab_display_start() == -16 && init_calls == 1);
    volatile uint32_t *out = registers + 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
}
static void start_failure(void) {
    initialize_ok = false;
    leave_failed_lease = true;
    assert(oslab_display_start() == -5);
    assert(oslab_display_start() == -16 && init_calls == 1);
    assert(oslab_display_stop() == -5 && shutdown_calls == 0);
    volatile uint32_t *out = registers + 1;
    assert(oslab_gpu_open(&out) == -16 && out == registers + 1);
}
int main(int argc, char **argv) {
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
