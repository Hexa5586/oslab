/* SPDX-License-Identifier: MIT */
/** @file
 * @brief 暂存 SYN_REPORT 前的事件，用户读取时只交付完整的更新。
 */
#include <oslab/input.h>

/**
 * @brief 在环形队尾追加一条记录，调用者已确认还有空间。
 * @param q 当前事件队列，count 小于 64。
 * @param item 已填好来源与序号的记录，按值保存。
 */
static void append(struct oslab_input_events *q, struct oslab_input_record item) {
    /* 下标越过数组末尾时回绕。队首即使相同，也能用 count 区分满队与空队。 */
    q->records[(q->head + q->count) % 64] = item;
    ++q->count;
}

/**
 * @brief 在更新边界用一条合成记录报告损失，恢复接收下一组事件。
 * @param q 正在溢出的队列，dropping 已包括旧队列和整组被丢弃的记录。
 */
static void overflow(struct oslab_input_events *q) {
    /* 先撤下所有旧记录，合成记录独自成组，不需要另加 SYN_REPORT。它也占用一个新序号。 */
    q->head = q->count = q->used = 0;
    append(q, (struct oslab_input_record){
        .type = UINT16_MAX, .code = 1, .value = q->dropping,
        .source = 0, .flags = 1, .sequence = q->sequence++
    });
    q->dropping = 0;
}

/**
 * @brief 按设备顺序接收一条事件，只在本组结束时发布完整更新或溢出记录。
 * @param q 已初始化的可写队列。暂存区跨调用保留，首次使用前清零。
 * @param raw 原始设备事件，类型和编号均为零表示本组结束。
 * @param source 此设备的来源编号，键盘为 1，指针设备为 2。
 */
void oslab_input_push(struct oslab_input_events *q, struct oslab_vinput_event raw,
                      uint16_t source) {
    bool last = raw.type == 0 && raw.code == 0;
    /* 每条原始记录都占用序号。即使这组后来被丢弃，下一条记录也不会复用它的序号。 */
    struct oslab_input_record event = {raw.type, raw.code, raw.value, source, 0, q->sequence++};
    /* 第 17 条使本组超长。一直数到本组结束，再公布丢弃总数。 */
    if (q->used == 16 && !q->dropping) {
        /* 先统计已经可读和暂存的记录，立即撤下它们。刚收到的第 17 条在下面一并计入。 */
        q->dropping = (int32_t)(q->count + q->used);
        q->head = q->count = q->used = 0;
    }
    if (q->dropping) {
        /* 异常长的输入流也不能让有符号计数溢出。即便计数到顶，仍要等待同步记录才能结束本组。 */
        if (q->dropping < INT32_MAX)
            ++q->dropping;
        if (last)
            overflow(q);
        return;
    }
    /* 同步记录也属于这组，先暂存再判断能否提交。没有收齐时读取方看不到其中任何一条。 */
    q->pending[q->used++] = event;
    if (!last)
        return;
    /* 单组长度合规，仍可能装不进环。比如旧队列有 64 条，新组有 2 条，就报告丢弃 66 条。 */
    if (q->count + q->used > 64) {
        q->dropping = (int32_t)(q->count + q->used);
        overflow(q);
        return;
    }
    /* 空间足够才按原序追加整组，完成后清空暂存计数，准备接收下一组。 */
    for (size_t i = 0; i < q->used; ++i)
        append(q, q->pending[i]);
    q->used = 0;
}

/**
 * @brief 计算从队首开始、在给定容量内结束于完整更新边界的最长前缀。
 * @param q 已初始化的只读队列。
 * @param capacity 最多检查的记录数，每条编码后占 16 字节。
 * @return 返回可整组取走的条数，首组都放不下或容量为 0 则返回 0。
 */
static size_t complete_prefix(const struct oslab_input_events *q, size_t capacity) {
    size_t count = 0;
    for (size_t i = 0; i < capacity && i < q->count; ++i) {
        const struct oslab_input_record *event = &q->records[(q->head + i) % 64];
        /* 普通更新以 EV_SYN/SYN_REPORT 结束，溢出记录单独成组。只在边界更新 count，跳过末尾的半组。 */
        if (event->type == UINT16_MAX || (event->type == 0 && event->code == 0))
            count = i + 1;
    }
    return count;
}

/**
 * @brief 按队列顺序预览若干完整更新。这里只复制，成功交给用户后再调用 commit 移除。
 * @param q 已初始化的事件队列，预览和提交之间不能再接收事件或移动队首。
 * @param out 与队列不重叠的内核数组，至少能写入 capacity 条记录。
 * @param capacity 按记录计的容量，允许 1 到 16。
 * @return 返回实际复制条数。指针为空、容量不合法、队列为空或首组放不下都返回 0。
 */
size_t oslab_input_peek(const struct oslab_input_events *q, struct oslab_input_record *out,
                        size_t capacity) {
    if (!q || !out || !capacity || capacity > 16)
        return 0;
    /* 先找到可交付的最后一个组边界，再将环尾和环首的记录顺序复制到连续的输出区。 */
    size_t count = complete_prefix(q, capacity);
    for (size_t i = 0; i < count; ++i)
        out[i] = q->records[(q->head + i) % 64];
    return count;
}

/**
 * @brief 从同一队列移除已经成功交付的完整更新，不搬动其余记录。
 * @param q 预览以来未改变的原队列。
 * @param count 刚才实际交付的条数，允许 0 到 16，0 不移动队首。
 * @return 成功返回 true。空指针、数量超出上限或存量、拆开完整组都返回 false，队列不变。
 */
bool oslab_input_commit(struct oslab_input_events *q, size_t count) {
    /* 若以 count 为容量找到的最长完整前缀更短，说明 count 越过队尾或落在一组中间。 */
    if (!q || count > 16 || complete_prefix(q, count) != count)
        return false;
    q->head = (q->head + count) % 64;
    q->count -= count;
    return true;
}
