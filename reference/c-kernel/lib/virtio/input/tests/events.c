/* SPDX-License-Identifier: MIT */
/* 用宿主机检查事件分组。这里无设备、页表和用户空间。 */
#include <assert.h>
#include <oslab/input.h>

/** @brief 向宿主测试队列放入一次完整的 A 键更新。
 * @param q 已清零或正在接收事件的队列。
 * @param value 按下传 1，松开传 0。
 */
static void send(struct oslab_input_events *q, int value) {
    /* 1 表示按键事件，30 表示 A。接着送入全零的 SYN_REPORT 才能组成完整更新。 */
    oslab_input_push(q, (struct oslab_vinput_event){1, 30, value}, 1);
    oslab_input_push(q, (struct oslab_vinput_event){0}, 1);
}

/** @brief 用内存中的事件验证分组、序号回绕和溢出后的恢复。
 * @return 全部断言为真时返回 0，否则在不符合预期的检查处停止。
 */
int main(void) {
    struct oslab_input_events q = {0};
    struct oslab_input_record out[16] = {{0}};

    /* 缺 SYN 或容量只够一条都不能交付。 */
    oslab_input_push(&q, (struct oslab_vinput_event){1, 30, 1}, 1);
    assert(oslab_input_peek(&q, out, 16) == 0);
    oslab_input_push(&q, (struct oslab_vinput_event){0}, 1);
    send(&q, 0);
    assert(oslab_input_peek(&q, out, 1) == 0);
    assert(!oslab_input_commit(&q, 1));
    assert(oslab_input_peek(&q, out, 3) == 2 && out[0].value == 1);
    assert(oslab_input_peek(&q, out, 16) == 4 && out[2].sequence == 2);
    assert(oslab_input_commit(&q, 2));
    assert(oslab_input_peek(&q, out, 16) == 2 && out[0].value == 0);
    assert(oslab_input_commit(&q, 2));

    /* 指针绕回队首，序号从 UINT32_MAX 回到零。 */
    q.sequence = UINT32_MAX;
    for (unsigned i = 0; i < 32; ++i)
        send(&q, 1);
    assert(oslab_input_peek(&q, out, 16) == 16);
    assert(out[0].sequence == UINT32_MAX && out[1].sequence == 0);
    send(&q, 0);
    assert(oslab_input_peek(&q, out, 1) == 1);
    /* 32 次按下占 64 条，再加这次松开的两条。队列满时用一条丢失通知概括这 66 条记录。 */
    assert(out[0].type == UINT16_MAX && out[0].value == 66 && out[0].sequence == 65);
    assert(oslab_input_commit(&q, 1));

    /* 超长更新一旦确定，旧记录即失效。末尾 SYN 到来时才知道最终丢弃数。 */
    send(&q, 1);
    for (unsigned i = 0; i < 17; ++i)
        oslab_input_push(&q, (struct oslab_vinput_event){1, 30, 0}, 1);
    assert(oslab_input_peek(&q, out, 16) == 0);
    oslab_input_push(&q, (struct oslab_vinput_event){0}, 1);
    send(&q, 0);
    assert(oslab_input_peek(&q, out, 2) == 1 && out[0].value == 20);
    assert(oslab_input_commit(&q, 1));
    assert(oslab_input_peek(&q, out, 2) == 2 && out[0].code == 30);
    assert(oslab_input_commit(&q, 2));
    assert(oslab_input_peek(&q, out, 16) == 0);
    return 0;
}
