/** @file
 * @brief 在用户地址空间和两种 Virtio 设备之间传送一帧像素或一批按键。
 */
#include "devices.h"
#include "memory.h"
#include "task.h"
#include <oslab/input.h>

/** @brief 当前键盘的驱动状态。初始全零，轮询前先看 initialized。 */
static struct oslab_input keyboard;
/** @brief 轮询积攒的按键记录。应用读走完整的一组以前，队首仍由内核保存。 */
static struct oslab_input_events events;

/** @brief 从总线第一个窗口开始找设备号 16 的显卡。
 * @return 显卡寄存器的内核虚拟地址。未映射或没有显卡时返回 NULL。
 */
volatile uint32_t *oslab_gpu_mmio(void) {
    /* 游标从 0 开始，只选首个匹配窗口，后面的窗口留给其他设备。 */
    size_t cursor = 0;
    return device_find(16, &cursor);
}

/** @brief 从用户空间复制一帧像素并同步提交，返回后用户可以立即复用原数组。
 * @param f 当前陷阱帧。a0 为用户地址，a1 为字节数，a2 和 a3 为像素宽高，a4 须为 1（BGRA8888）。
 * @return 成功返回 0。格式、尺寸或长度不符返回 -EINVAL，堆不足返回 -ENOMEM，其他错误沿用复制或显示服务的返回值。
 */
static int64_t display(struct trap_frame *f) {
    uint64_t pointer = f->x[10], length = f->x[11], width = f->x[12], height = f->x[13];
    /* 先限制原始参数再相乘，这里的积最多是 3686400。 */
    if (f->x[14] != 1 || width == 0 || height == 0 || width > 1280 || height > 720 ||
        length != width * height * 4)
        return -OSLAB_EINVAL;
    /* 先检查源区间，避免给一个无法读取的地址分配整帧内存。 */
    Space *space = task_current_space();
    int rc = user_validate(space, pointer, length, false);
    if (rc != 0)
        return rc;

    /* 交 1 × 1 的图像时，这里只取四个字节。设备最小尺寸由驱动在自己的帧里补齐。 */
    uint8_t *frame = oslab_heap_alloc(length, 0);
    if (frame == NULL)
        return -OSLAB_ENOMEM;
    rc = user_copy_in(space, frame, pointer, length);
    if (rc == 0)
        rc = oslab_display_present(frame, length, (uint32_t)width, (uint32_t)height);
    /* 驱动已用完副本。复制失败或提交失败也要归还这一帧占的堆空间。 */
    oslab_heap_free(frame);
    return rc;
}

/** @brief 从设备号同为 18 的键盘和指针设备中，挑出支持 A 键的设备并启动队列。
 * @return 成功或已启动返回 0。找不到键盘返回 -ENODEV，启动失败返回 -EIO。
 */
int input_init(void) {
    if (keyboard.device.initialized)
        return 0;
    size_t cursor = 0;
    volatile uint32_t *r;
    while ((r = device_find(18, &cursor)) != NULL) {
        /* 30 是 A 的按键编号。跳过不支持它的设备，游标会从下个窗口接着找。 */
        if (!oslab_vinput_has_key(r, 30))
            continue;
        if (!oslab_input_start(&keyboard, r, 1))
            return -OSLAB_EIO;
        oslab_printf("OSLAB_VIRTIO_INPUT_READY device_id=18 transport_version=2 "
                     "source=keyboard queue=64\n");
        return 0;
    }
    return -OSLAB_ENODEV;
}

/** @brief 在串口等待间隙取回已到达的键盘事件。未启动时不访问寄存器，也不等待下次按键。 */
void graphics_poll(void) {
    /* 初次启动时串口已能使用，键盘可能还没接入，不能提前碰它的队列。 */
    if (keyboard.device.initialized)
        (void)oslab_input_poll(&keyboard, &events);
}

/** @brief 按完整更新读取键盘记录。写到用户空间以后才允许队列前进。
 * @param f 陷阱帧。a0 为用户目标地址，a1 为容量（1 至 16 条），a2 为保留标志，须传 0。
 * @return 返回写出的记录数。无完整更新或放不下队首一组时返回 0。参数、设备或写回错误返回负错误码。
 */
static int64_t input_read(struct trap_frame *f) {
    uint64_t address = f->x[10], capacity = f->x[11];
    /* 每条记录占 16 字节。先排除乘法溢出，再判断条数，这两种失败对应不同错误。 */
    if (capacity > UINT64_MAX / 16)
        return -OSLAB_EOVERFLOW;
    if (capacity < 1 || capacity > 16 || f->x[12] != 0)
        return -OSLAB_EINVAL;
    if (!keyboard.device.initialized)
        return -OSLAB_ENODEV;

    graphics_poll();
    struct oslab_input_record batch[16];
    /* 先看能交付几条。没有完整更新时不读取用户地址，也不删除半组事件。 */
    size_t n = oslab_input_peek(&events, batch, capacity);
    if (!n)
        return 0;
    /* 检查用户声明的完整容量，只复制实际返回的记录。失败时队首不动。 */
    Space *space = task_current_space();
    int rc = user_validate(space, address, capacity * sizeof(batch[0]), true);
    if (rc != 0)
        return rc;
    rc = user_copy_out(space, address, batch, n * sizeof(batch[0]));
    if (rc != 0)
        return rc;
    return oslab_input_commit(&events, n) ? (int64_t)n : -OSLAB_EIO;
}

/** @brief 分派显示提交和输入读取。
 * @param frame 当前陷阱帧。上层已筛选调用号，这里只在两种操作间选择。
 * @return 显示成功为 0，输入成功为记录数。没有当前任务返回 -ENOSYS，其他失败沿用被调函数的负错误码。
 */
int64_t graphics_syscall(struct trap_frame *frame) {
    /* 两个调用都要借用当前任务的页表，启动期的内核代码没有这份上下文。 */
    if (task_current_id() == 0)
        return -OSLAB_ENOSYS;
    return frame->x[17] == OSLAB_SYS_DISPLAY_SUBMIT ? display(frame) : input_read(frame);
}
