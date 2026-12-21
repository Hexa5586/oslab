/** @file
 * @brief 一条队列里有两种先后顺序。records 保存发来的消息，waiters 记下等消息的任务号。
 * 发送唤醒一个人，删除则要唤醒所有人。
 */

#include "services.h"

/** @brief 全内核共享的队列槽数。队列号低 32 位的合法范围是 0 到 SLOTS - 1。 */
#define SLOTS OSLAB_MQ_QUEUE_SLOTS

/** @brief 一条队列最多保存的完整记录数，也是环形数组回绕的模数。 */
#define RECORDS OSLAB_MQ_RECORDS_PER_QUEUE

/** @brief 一个可反复使用的队列槽。删除时丢弃消息和等待关系，代次一直保留到下次创建。 */
struct queue {
    uint32_t generation; /**< 第几次使用这个槽。初值 0，首次分配变为 1，达到 31 位上限后不再复用。 */
    bool active, bound, completed; /**< active 表示已占用，bound 表示已预约，completed 表示通知已入队尚未领走。 */
    uint64_t owner, child; /**< owner 是创建者任务号，0 代表内核。child 仅在 bound 时有效，记录预约的子任务号。 */
    struct oslab_mq_record records[RECORDS]; /**< 存放完整记录副本的环形数组，只有从 head 开始的 count 条有效。 */
    size_t head, count, waiting; /**< head 是队首下标，count 是未读记录数，waiting 是仍登记在册的等待人数。 */
    uint64_t waiters[TASK_CAPACITY]; /**< 前 waiting 项按登记顺序保存接收者任务号，每个任务至多登记一次。 */
};

/** @brief 全局队列表。开机时所有槽为空，后续按槽号和代次一起判断一个队列号是否仍然有效。 */
static struct queue queues[SLOTS];

/**
 * @brief 编码占用中队列的标识，最高位留给负错误码。
 * @param i 已确认有效的槽号，范围为 0 到 SLOTS - 1。
 * @return 第 32 至 62 位是代次，低 32 位是槽号，结果一定是正数。
 */
static uint64_t queue_id(size_t i) {
    /* 先扩宽至 64 位再左移，否则会丢掉要放进高半部的代次。 */
    return (uint64_t)queues[i].generation << 32 | i;
}

/**
 * @brief 检查队列号编码，再核对这个槽是否还属于原来的队列。
 * @param id 同时包含槽号和代次的队列号。
 * @param slot 成功时接收数组下标，失败时保持不变。
 * @return 有效返回 0，编码越界返回 -EINVAL，槽已空闲或代次过期返回 -EIDRM。
 */
static int live(uint64_t id, size_t *slot) {
    uint32_t i = (uint32_t)id, generation = (uint32_t)(id >> 32);
    /* 只有低 32 位落在表内才能取 queues[i]。代次为零或符号位置位也不是合法编码。 */
    if (i >= SLOTS || !generation || generation > OSLAB_MQ_QUEUE_GENERATION_MAX)
        return -OSLAB_EINVAL;
    if (!queues[i].active || queues[i].generation != generation)
        return -OSLAB_EIDRM;
    *slot = i;
    return 0;
}

/**
 * @brief 从 0 号槽开始寻找可用位置。代次耗尽的槽不再分配，防止旧编号重新生效。
 * @param owner 已验证的创建者任务号，0 表示内核。
 * @param out 成功时接收新队列号的可写内核地址，失败时不改。
 * @return 成功返回 0，没有可分配的槽返回 -ENOSPC。
 */
static int create(uint64_t owner, uint64_t *out) {
    for (size_t i = 0; i < SLOTS; i++) {
        struct queue *q = &queues[i];
        if (q->active || q->generation == OSLAB_MQ_QUEUE_GENERATION_MAX)
            continue;
        /* 开机或删除时已经将消息和等待人数清零。先增加代次，再把新编号交给创建者。 */
        q->generation++;
        q->active = true;
        q->owner = owner;
        *out = queue_id(i);
        return 0;
    }
    return -OSLAB_ENOSPC;
}

/**
 * @brief 删除自己创建的队列，丢弃未读记录并唤醒所有等待者。
 * @param owner 发起删除的任务号，0 代表内核。
 * @param id 要删除的队列号，必须仍指向原来的队列。
 * @return 成功返回 0。编码错误、队列已删除、非创建者分别返回 -EINVAL、-EIDRM、-EPERM。
 */
static int destroy(uint64_t owner, uint64_t id) {
    size_t i;
    int rc = live(id, &i);
    if (rc)
        return rc;
    struct queue *q = &queues[i];
    if (q->owner != owner)
        return -OSLAB_EPERM;
    uint64_t waiters[TASK_CAPACITY];
    size_t n = q->waiting;
    /* 要清空槽内的等待表，先复制还要唤醒的人。 */
    memcpy(waiters, q->waiters, n * sizeof(*waiters));
    bool bound = q->bound;
    uint64_t child = q->child;
    /* 先使旧编号失效再唤醒。即使同一槽立即被复用，等待者重新检查原编号也会得到 -EIDRM。 */
    q->active = false;
    q->count = q->head = q->waiting = 0;
    q->bound = q->completed = false;
    for (size_t j = 0; j < n; j++)
        task_wake(waiters[j]);
    /* 销毁队列也会撤销完成通知。保留的子任务号用于判断是否需要归还前台。 */
    if (bound)
        services_completion_cancelled(owner, child);
    return 0;
}

/**
 * @brief 撤掉退出者在所有队列的等待，销毁它创建的队列并唤醒其他接收者。
 * @param owner 正在退出的任务号。它可能创建了甲队列，同时在乙队列等待。
 */
void mq_task_exit(uint64_t owner) {
    for (size_t i = 0; i < SLOTS; i++) {
        struct queue *q = &queues[i];
        for (size_t j = 0; j < q->waiting;) {
            if (q->waiters[j] != owner) {
                j++;
                continue;
            }
            /* 空出的下标由后面的人递补。两段内存重叠，移动后还要检查同一个 j。 */
            memmove(q->waiters + j, q->waiters + j + 1, (--q->waiting - j) * sizeof(uint64_t));
        }
        /* 只有主人退出才删除队列。 */
        if (q->active && q->owner == owner)
            (void)destroy(owner, queue_id(i));
    }
}

/**
 * @brief 只检查能否为子任务预留队列。此时尚未占用，装载失败无需撤销。
 * @param owner 要收取退出结果的父任务号。
 * @param id 父任务自己的空队列号。
 * @return 可用返回 0，队列无效沿用 live 的错误码，非创建者返回 -EPERM，非空或已有预约返回 -EBUSY。
 */
int mq_validate_completion(uint64_t owner, uint64_t id) {
    size_t i;
    int rc = live(id, &i);
    if (rc)
        return rc;
    struct queue *q = &queues[i];
    if (q->owner != owner)
        return -OSLAB_EPERM;
    if (q->count || q->bound)
        return -OSLAB_EBUSY;
    /* 父任务可能换了一个空队列来申请。只要它在任何槽中还有未解除的预约，都不能再预约。 */
    for (size_t j = 0; j < SLOTS; j++)
        if (queues[j].bound && queues[j].owner == owner)
            return -OSLAB_EBUSY;
    return 0;
}

/**
 * @brief 让一个孩子的退出结果独占一个队列，直到成功收取或队列被删。
 * @param owner 接收通知的父任务号。
 * @param id 父任务创建的空队列号。
 * @param child 已就绪的孩子，或 spawn 装好程序后即将分配给孩子的任务号。
 * @return 成功返回 0，孩子已有预约返回 -EBUSY，其他错误沿用队列检查结果。失败不改变队列。
 */
int mq_reserve_completion(uint64_t owner, uint64_t id, uint64_t child) {
    int rc = mq_validate_completion(owner, id);
    if (rc)
        return rc;
    for (size_t j = 0; j < SLOTS; j++)
        /* 同一个孩子只向一个队列报告退出。 */
        if (queues[j].bound && queues[j].child == child)
            return -OSLAB_EBUSY;
    /* 从资格检查到写入预约之间没有切换任务。若此时队列失效，说明内核内部状态出错。 */
    size_t i;
    if (live(id, &i))
        kernel_fail("完成队列在事务内失效");
    /* 先进入“已预约、未投递”状态。普通发送从此刻起就不能占用这个槽。 */
    queues[i].bound = true;
    queues[i].completed = false;
    queues[i].child = child;
    return 0;
}

/**
 * @brief 在前台子任务退出时查找仍保留通知预约的父任务。
 * @param child 准备交还标准输入的子任务号。
 * @return 返回关联的父任务号。父任务已退出、撤销通知或从未预约时返回 0。
 */
uint64_t mq_foreground_parent(uint64_t child) {
    /* 只有 bound 为真时 child 字段才有效。已经解除预约的槽可能仍保留旧编号。 */
    for (size_t i = 0; i < SLOTS; i++)
        if (queues[i].bound && queues[i].child == child)
            return queues[i].owner;
    return 0;
}

/**
 * @brief 把完整记录复制到队尾，再请调度器唤醒最早登记的一名接收者。
 * @param i 已确认有效的队列槽号。
 * @param record 指向已构造好的内核记录，只在本次调用中借用。
 * @return 成功返回 0。队满返回 -EAGAIN，不改变队列或唤醒任务。
 */
static int publish(size_t i, const struct oslab_mq_record *record) {
    struct queue *q = &queues[i];
    if (q->count == RECORDS)
        return -OSLAB_EAGAIN;
    /* 队尾在队首之后 count 个位置。用余数回到数组开头，单独的 count 能区分满和空。 */
    q->records[(q->head + q->count) % RECORDS] = *record;
    q->count++;
    /* 这里只取走等待者的编号。记录还在，等真正收取成功才出队。 */
    if (q->waiting) {
        uint64_t waiter = q->waiters[0];
        memmove(q->waiters, q->waiters + 1, --q->waiting * sizeof(uint64_t));
        task_wake(waiter);
    }
    return 0;
}

/**
 * @brief 在任务槽回收前复制退出结果，使父任务在孩子消失后仍可读到通知。
 * @param child 正在退出的子任务号，没有预约或通知已投递时不再入队。
 * @param status 正常退出取低 8 位，因用户异常终止时为 -1。
 * @param reason 完成原因，区分主动退出和用户异常。
 */
void mq_complete_task(uint64_t child, int32_t status, uint32_t reason) {
    for (size_t i = 0; i < SLOTS; i++) {
        struct queue *q = &queues[i];
        if (!q->bound || q->child != child || q->completed)
            continue;
        /* 预约时队列为空，预约后又禁止普通发送。如果此处非空，说明此前的约束已被破坏。 */
        if (q->count)
            kernel_fail("完成事件预留队列非空");
        /* 只填完成通知字段，指定初始化器将正文长度、载荷和保留字段全部置零。 */
        struct oslab_mq_record record = {.kind = OSLAB_MQ_RECORD_KIND_TASK_COMPLETION,
                                         .source_task_id = child,
                                         .completion_status = status,
                                         .completion_reason = reason};
        /* 这时仍保留 bound。只有接收者成功复制通知后才允许普通消息进入。 */
        q->completed = true;
        if (publish(i, &record))
            kernel_fail("完成事件预留容量损坏");
        return;
    }
}

/**
 * @brief 由内核补齐发送者身份并发送一条普通消息，不能由请求指定记录类型。
 * @param source 已核实的发送任务号，0 表示内核。
 * @param id 目标队列号，发送者不必是创建者。
 * @param message 完整内核请求，载荷有效长度为 0 到 64 字节，其余字节必须为零。
 * @return 成功返回 0。队列失效沿用 live 的错误码，预约中返回 -EBUSY，格式错误返回 -EINVAL，队满返回 -EAGAIN。
 */
static int send(uint64_t source, uint64_t id, const struct oslab_mq_message *message) {
    size_t i;
    int rc = live(id, &i);
    if (rc)
        return rc;
    if (queues[i].bound)
        return -OSLAB_EBUSY;
    if (message->requested_kind || message->payload_length > OSLAB_MQ_PAYLOAD_BYTES)
        return -OSLAB_EINVAL;
    /* 整段载荷会按固定宽度复制。只允许有效前缀携带数据，前缀内部可以包含零。 */
    for (size_t j = message->payload_length; j < OSLAB_MQ_PAYLOAD_BYTES; j++)
        if (message->payload[j])
            return -OSLAB_EINVAL;
    /* 由内核写入普通消息类型和来源，未列出的字段自动清零。 */
    struct oslab_mq_record record = {.kind = OSLAB_MQ_RECORD_KIND_ORDINARY,
                                     .payload_length = message->payload_length,
                                     .source_task_id = source};
    memcpy(record.payload, message->payload, sizeof(record.payload));
    return publish(i, &record);
}

/**
 * @brief 接收一条记录。先检查整个目的区，即使队列为空，错误地址也会立即返回。
 * @param receiver 当前用户任务号，用来登记等待和重新唤醒。
 * @param id 要接收的队列号。没有消息时阻塞，醒来后重查。
 * @param pointer 接收 96 字节完整记录的用户虚拟地址。
 * @return 交付成功返回 0，队列号错误、队列被删除或地址无效返回负错误码。复制失败不取走记录。
 */
static int receive(uint64_t receiver, uint64_t id, uint64_t pointer) {
    size_t i;
    int rc = live(id, &i);
    if (rc)
        return rc;
    rc = user_validate(task_current_space(), pointer, sizeof(struct oslab_mq_record), true);
    if (rc)
        return rc;

    /* 醒来时，可能有人已经取走了消息，也可能队列已被删掉。两种情况都要从头查起。 */
    for (;;) {
        rc = live(id, &i);
        if (rc)
            return rc;
        struct queue *q = &queues[i];
        if (q->count) {
            struct oslab_mq_record *record = &q->records[q->head];
            /* 如果拷贝失败，队首照旧，下一次还可以重试。 */
            rc = user_copy_out(task_current_space(), pointer, record, sizeof(*record));
            if (rc)
                return rc;
            /* 成功交付以后，普通消息才能再次占用这条队列。 */
            if (record->kind == OSLAB_MQ_RECORD_KIND_TASK_COMPLETION)
                q->bound = q->completed = false;
            /* 先按环形数组容量把队首推进一格，再减少有效条数。无须搬动其余记录。 */
            q->head = (q->head + 1) % RECORDS;
            q->count--;
            return 0;
        }

        /* 单核，陷阱处理期间 SIE 关闭。从登记到阻塞之间没有其他任务能进来发送消息。 */
        bool registered = false;
        for (size_t j = 0; j < q->waiting; j++)
            if (q->waiters[j] == receiver)
                registered = true;
        /* 重复唤醒不能让同一个任务排两次队。每个任务至多占一项，等待表容量足够。 */
        if (!registered) {
            if (q->waiting == TASK_CAPACITY)
                kernel_fail("队列等待人数超过任务容量");
            q->waiters[q->waiting++] = receiver;
        }
        /* 只带着队列号阻塞。执行到下一轮循环时，旧槽可能已经属于另一个队列。 */
        task_block_queue(id);
    }
}

/**
 * @brief 以指定身份创建一个空队列，供内核直接调用。
 * @param owner 创建者任务号，须为存活任务或表示内核的 0。
 * @param out 可写的内核输出地址。成功时接收新队列号，失败时有效输出保持为 0。
 * @return 成功返回 0，输出为空或身份无效返回 -EINVAL，无可用槽返回 -ENOSPC。
 */
int32_t oslab_mq_create(uint64_t owner, uint64_t *out) {
    if (!out)
        return -OSLAB_EINVAL;
    /* 先为所有失败分支留下无效编号，避免调用者误用上一次创建的结果。 */
    *out = 0;
    if (owner && !task_live(owner))
        return -OSLAB_EINVAL;
    return create(owner, out);
}

/**
 * @brief 用内核指定的身份删除队列，唤醒阻塞在原队列上的接收者。
 * @param owner 存活的创建者任务号，内核自己的队列传 0。
 * @param id 目标队列号，须包含创建时的代次。
 * @return 成功返回 0，身份或编码无效返回 -EINVAL，队列过期返回 -EIDRM，权限不足返回 -EPERM。
 */
int32_t oslab_mq_destroy(uint64_t owner, uint64_t id) {
    /* 退出后尚未回收的任务仍有编号，但已不能用它的身份请求删除。 */
    if (owner && !task_live(owner))
        return -OSLAB_EINVAL;
    return destroy(owner, id);
}

/**
 * @brief 发送内核内存中的普通消息，成功时最多唤醒一名接收者。
 * @param source 内核可传 0，其他值必须是存活任务号。
 * @param id 目标队列号。
 * @param message 调用期间可读的完整请求，发送后队列持有副本。
 * @return 成功返回 0，身份、请求或编码非法返回 -EINVAL，队列过期、预约中、队满分别返回 -EIDRM、-EBUSY、-EAGAIN。
 */
int32_t oslab_mq_send(uint64_t source, uint64_t id, const struct oslab_mq_message *message) {
    /* 调用者提供的是内核地址，因此只在这里检查空指针和身份，消息格式由 send 统一检查。 */
    if (!message || (source && !task_live(source)))
        return -OSLAB_EINVAL;
    return send(source, id, message);
}

/**
 * @brief 处理用户的创建、删除、发送或接收请求，身份只取当前任务号。
 * @param f 保存用户寄存器的陷阱帧。a7 是调用号，a0 是已有队列号，收发时 a1 是用户缓冲区地址。
 * @return 创建成功返回正队列号，其他操作成功返回 0，失败返回负错误码。接收可能阻塞。
 */
int64_t mq_syscall(struct trap_frame *f) {
    uint64_t owner = task_current_id(), id = f->x[10], pointer = f->x[11];
    if (!owner)
        return -OSLAB_ENOSYS;
    int rc;
    size_t slot;
    switch (f->x[17]) {
    case OSLAB_SYS_MQ_CREATE:
        /* 创建不使用传入的 a0。只有创建成功，局部变量 id 才是要返回的新编号。 */
        rc = create(owner, &id);
        return rc ? rc : (int64_t)id;
    case OSLAB_SYS_MQ_DESTROY:
        return destroy(owner, id);
    case OSLAB_SYS_MQ_RECV:
        return receive(owner, id, pointer);
    case OSLAB_SYS_MQ_SEND: {
        /* 先确认队列号，再从用户地址复制固定大小的请求。用户不能直接写队列中的记录。 */
        rc = live(id, &slot);
        if (rc)
            return rc;
        /* 已经留给孩子的队列要先报 -EBUSY，即使用户请求所在的页也有问题。 */
        if (queues[slot].bound)
            return -OSLAB_EBUSY;
        struct oslab_mq_message message;
        rc = user_copy_in(task_current_space(), &message, pointer, sizeof(message));
        return rc ? rc : send(owner, id, &message);
    }
    default:
        return -OSLAB_ENOSYS;
    }
}
