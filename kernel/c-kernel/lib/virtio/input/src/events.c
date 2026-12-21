/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 暂存 SYN_REPORT 前的事件，用户读取时只交付完整的更新。
 */
#include <oslab/input.h>

static void append(struct oslab_input_events *q, struct oslab_input_record item) {
    q->records[(q->head + q->count) % 64] = item;
    ++q->count;
}

static void overflow(struct oslab_input_events *q) {
    q->head = q->count = q->used = 0;
    append(q, (struct oslab_input_record){
        .type = UINT16_MAX, .code = 1, .value = q->dropping,
        .source = 0, .flags = 1, .sequence = q->sequence++
    });
    q->dropping = 0;
}

void oslab_input_push(struct oslab_input_events *q, struct oslab_vinput_event raw,
                      uint16_t source) {
    bool last = raw.type == 0 && raw.code == 0;
    struct oslab_input_record event = {raw.type, raw.code, raw.value, source, 0, q->sequence++};
    /* 第 17 条使本组超长。一直数到本组结束，再公布丢弃总数。 */
    if (q->used == 16 && !q->dropping) {
        q->dropping = (int32_t)(q->count + q->used);
        q->head = q->count = q->used = 0;
    }
    if (q->dropping) {
        if (q->dropping < INT32_MAX)
            ++q->dropping;
        if (last)
            overflow(q);
        return;
    }
    q->pending[q->used++] = event;
    if (!last)
        return;
    if (q->count + q->used > 64) {
        q->dropping = (int32_t)(q->count + q->used);
        overflow(q);
        return;
    }
    for (size_t i = 0; i < q->used; ++i)
        append(q, q->pending[i]);
    q->used = 0;
}

/* 溢出记录单独构成一组。普通更新的末项为 EV_SYN/SYN_REPORT。 */
static size_t complete_prefix(const struct oslab_input_events *q, size_t capacity) {
    size_t count = 0;
    for (size_t i = 0; i < capacity && i < q->count; ++i) {
        const struct oslab_input_record *event = &q->records[(q->head + i) % 64];
        if (event->type == UINT16_MAX || (event->type == 0 && event->code == 0))
            count = i + 1;
    }
    return count;
}

size_t oslab_input_peek(const struct oslab_input_events *q, struct oslab_input_record *out,
                        size_t capacity) {
    if (!q || !out || !capacity || capacity > 16)
        return 0;
    size_t count = complete_prefix(q, capacity);
    for (size_t i = 0; i < count; ++i)
        out[i] = q->records[(q->head + i) % 64];
    return count;
}

bool oslab_input_commit(struct oslab_input_events *q, size_t count) {
    if (!q || count > 16 || complete_prefix(q, count) != count)
        return false;
    q->head = (q->head + count) % 64;
    q->count -= count;
    return true;
}
