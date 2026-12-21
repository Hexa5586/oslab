/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 将输入设备的两条队列接入内核已有的 DMA 回调表。
 */
#include <oslab/graphics.h>
#include <oslab/input.h>

/* 输入库的 cookie 指向本实例内的槽，原租约完整留在槽里。 */
static bool allocate(void *ctx, size_t bytes, size_t alignment, struct oslab_vinput_lease *out) {
    struct oslab_input *input = ctx;
    for (size_t i = 0; i < 2; ++i) {
        struct oslab_vgpu_lease *lease = &input->queues[i];
        if (lease->cpu)
            continue;
        if (!input->ops->allocate(input->context, bytes, alignment, lease))
            return false;
        *out = (struct oslab_vinput_lease){lease, lease->cpu, lease->bytes, lease->gpa};
        return true;
    }
    return false;
}

static bool pin(void *ctx, struct oslab_vinput_lease *view) {
    struct oslab_input *input = ctx;
    struct oslab_vgpu_lease *lease = view->cookie;
    return input->ops->pin(input->context, lease);
}

static void unpin(void *ctx, struct oslab_vinput_lease *view) {
    struct oslab_input *input = ctx;
    input->ops->unpin(input->context, view->cookie);
}

static bool gpa(void *ctx, const struct oslab_vinput_lease *view, size_t offset,
                size_t bytes, uint64_t *out) {
    struct oslab_input *input = ctx;
    return input->ops->gpa(input->context, view->cookie, offset, bytes, out);
}

static bool release(void *ctx, struct oslab_vinput_lease *view) {
    struct oslab_input *input = ctx;
    struct oslab_vgpu_lease *lease = view->cookie;
    if (!input->ops->release(input->context, lease))
        return false;
    *lease = (struct oslab_vgpu_lease){0};
    *view = (struct oslab_vinput_lease){0};
    return true;
}

/* 固定平台的 RAM 有缓存一致性。两次交接仍须保证读写顺序。 */
static void sync_device(void *ctx, const struct oslab_vinput_lease *p, size_t offset, size_t bytes) {
    (void)ctx;
    (void)p;
    (void)offset;
    (void)bytes;
    __asm__ volatile("fence rw, w" ::: "memory");
}

static void sync_cpu(void *ctx, const struct oslab_vinput_lease *p, size_t offset, size_t bytes) {
    (void)ctx;
    (void)p;
    (void)offset;
    (void)bytes;
    __asm__ volatile("fence r, rw" ::: "memory");
}

static void poll_yield(void *ctx) {
    struct oslab_input *input = ctx;
    input->ops->yield(input->context);
}

static const struct oslab_vinput_dma_ops shared = {
    allocate, pin, unpin, gpa, sync_device, sync_cpu, release, poll_yield
};

bool oslab_input_start(struct oslab_input *input, volatile uint32_t *registers, uint16_t source) {
    if (!input || !registers || input->ops || (source != 1 && source != 2))
        return false;
    if (source == 1 && !oslab_vinput_has_key(registers, 30))
        return false;
    const struct oslab_vgpu_dma_ops *ops = oslab_dma_ops(&input->context);
    if (!ops || !ops->allocate || !ops->pin || !ops->unpin || !ops->gpa ||
        !ops->release || !ops->yield)
        return false;
    input->ops = ops;
    input->source = source;
    if (oslab_vinput_init(&input->device, registers, &shared, input))
        return true;
    /* 已经发布过队列时，必须先确认完成复位。失败后仍保留 input。 */
    (void)oslab_input_stop(input);
    return false;
}

bool oslab_input_stop(struct oslab_input *input) {
    if (!input)
        return false;
    if (input->ops) {
        if (input->device.registers && !oslab_vinput_shutdown(&input->device))
            return false;
        input->ops = NULL;
    }
    return true;
}

size_t oslab_input_poll(struct oslab_input *input, struct oslab_input_events *events) {
    if (!input || !events)
        return 0;
    struct oslab_vinput_event raw;
    size_t n = 0;
    while (n < 32 && oslab_vinput_next(&input->device, &raw)) {
        oslab_input_push(events, raw, input->source);
        ++n;
    }
    return n;
}
