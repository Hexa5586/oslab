/** @file
 * @brief 同一次开机，固定两个 timer 任务，只改变时间片。每组都在两个任务结束后才输出。
 */
#include "study.h"
#include <kernel-c.h>

/** @brief RV64 virt 的 time 计数器每毫秒增加 10000 拍。 */
#define TICKS_PER_MS UINT64_C(10000)
/** @brief 调度器每次分派都从当前时刻算一整片。 */
uint64_t slice_ticks = TICKS_PER_MS;

/** @brief 只保存当前这对任务的测量数据，下一对开始前清零。 */
static struct {
    unsigned count;     /**< 已创建的任务数，先 A 后 B，最多两个。 */
    uint64_t id[2];     /**< 任务号按创建次序保存，不能假定每次都从 1 开始。 */
    uint64_t ready;     /**< B 初次入队后读到的绝对时刻，此时 A 也在队中。 */
    uint64_t first[2];  /**< 初次选中 A、B 的绝对时刻，0 表示尚未选中。 */
    uint64_t end[2];    /**< A、B 写入退出状态后的时刻，0 表示尚未退出。 */
    size_t picks;       /**< 已保留的分派次数，包含同一任务连跑两片的情况。 */
    char trace[2048];   /**< 每次分派一个字母，最后留一个零字节。 */
    size_t used;        /**< 已缓存的进度输出字节数。 */
    uint8_t text[1024]; /**< 两人各六行。若换了负载导致越界，停止本次测量。 */
} sample;

/** @brief 只在一对 timer 任务的创建、运行和回收期间为真。 */
static bool measuring;

/** @brief A 已经在队中。创建第二个任务并入队后，计时从此开始。
 * @param id 刚创建的正整数任务号。
 */
void study_ready(uint64_t id) {
    if (!measuring)
        return;
    if (sample.count == 2)
        kernel_fail("多于两个任务");
    sample.id[sample.count++] = id;
    if (sample.count == 2)
        sample.ready = ticks_now();
}

/** @brief 将本次的两个任务号映射为记录中的数组下标。
 * @param id 调度器传来的任务号。
 * @return A 为 0，B 为 1。未知任务意味着测量条件变了，停止运行。
 */
static unsigned index_of(uint64_t id) {
    if (sample.count != 2 || (id != sample.id[0] && id != sample.id[1]))
        kernel_fail("分派了本轮以外的任务");
    return id == sample.id[0] ? 0U : 1U;
}

/** @brief 在切换页表之前读钟。每次选中都记下字母，便于核对交接次数。
 * @param id 调度器刚选中的任务号。
 */
void study_pick(uint64_t id) {
    if (!measuring)
        return;
    uint64_t now = ticks_now();
    unsigned i = index_of(id);
    if (!sample.first[i])
        sample.first[i] = now;
    if (sample.picks >= sizeof sample.trace - 1)
        kernel_fail("分派记录已满");
    sample.trace[sample.picks++] = i ? 'B' : 'A';
}

/** @brief 在退出清理和栈回收之前读钟。
 * @param id 退出的任务号。
 */
void study_exit(uint64_t id) {
    if (measuring) {
        uint64_t now = ticks_now();
        sample.end[index_of(id)] = now;
    }
}

/** @brief 只延后发往硬件的部分。用户程序仍调用 write，内核仍检查地址、复制数据。
 * @param data 本次要写出的字节。
 * @param size 本次写出的字节数，不含额外的结束符。
 */
void study_write(const uint8_t *data, size_t size) {
    if (!measuring) {
        uart_write(data, size);
        return;
    }
    if (size > sizeof sample.text - sample.used)
        kernel_fail("用户进度输出已满");
    memcpy(sample.text + sample.used, data, size);
    sample.used += size;
}

/** @brief 原样输出 64 位时钟读数，毫秒换算和比较在虚拟机外完成。
 * @param ms 当前时间片，取 1、2、5、10 毫秒之一。
 */
static void report(unsigned ms) {
    /* 一份十进制读数最多 20 位，最后还需要一个零字节。 */
    char r[21], a[21], b[21], ea[21], eb[21];
    teaching_decimal(sample.ready, r);
    teaching_decimal(sample.first[0], a);
    teaching_decimal(sample.first[1], b);
    teaching_decimal(sample.end[0], ea);
    teaching_decimal(sample.end[1], eb);
    uart_write(sample.text, sample.used);
    oslab_printf("[slice] %u %s %s %s %s %s %s\n", ms, r, a, b, ea, eb, sample.trace);
}

/** @brief 四轮轮换起点，再按相反的次序跑四轮。每档在每个位置出现两次。 */
void study_run(void) {
    static const unsigned ms[] = {1, 2, 5, 10}; /**< 只改变这个量，串口轮询间隔保持原值。 */
    for (unsigned round = 0; round < 8; ++round) {
        for (unsigned j = 0; j < 4; ++j) {
            unsigned pos = round < 4 ? j : 3 - j;
            unsigned q = ms[(round + pos) % 4];
            memset(&sample, 0, sizeof sample);
            slice_ticks = q * TICKS_PER_MS;
            oslab_printf("[begin] %u %u\n", round + 1, q);
            measuring = true;
            if (teaching_run("timer"))
                kernel_fail("计时任务未正常退出");
            measuring = false;
            report(q);
        }
    }
    slice_ticks = TICKS_PER_MS;
    oslab_printf("[study done]\n");
}
