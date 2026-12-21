/* SPDX-License-Identifier: MIT */
/* 不带参数时伸缩用户堆。传入模式名后，还可用来观察任务切换和消息收发。 */
#include <stddef.h>
#include <stdint.h>
#include "oslab/brk.h"
#include "oslab/mq.h"
#include "oslab/syscall.h"
#include "oslab/string.h"

static uint64_t length(const char *text) {
    uint64_t n = 0;
    while (text[n] != '\0') ++n;
    return n;
}

static int text(const char *value) {
    uint64_t bytes = length(value), offset = 0;
    while (offset < bytes) {
        int64_t n = oslab_sys_write(1, value + offset, bytes - offset);
        if (n <= 0 || (uint64_t)n > bytes - offset) return 1;
        offset += (uint64_t)n;
    }
    return 0;
}

static int number(uint64_t value) {
    char digits[21];
    unsigned end = 20;
    digits[end] = '\0';
    do { digits[--end] = (char)('0' + value % 10); value /= 10; } while (value);
    return text(digits + end);
}

static int equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int decimal(const char *value, uint64_t *out) {
    uint64_t n = 0;
    if (*value == '\0') return 1;
    for (; *value; ++value) {
        if (*value < '0' || *value > '9') return 1;
        unsigned digit = (unsigned)(*value - '0');
        if (n > (UINT64_MAX - digit) / 10) return 1;
        n = n * 10 + digit;
    }
    *out = n;
    return 0;
}

static int address(uintptr_t value) {
    static const char hex[] = "0123456789abcdef";
    char digits[19];
    unsigned pos = sizeof(digits);
    digits[--pos] = '\0';
    do { digits[--pos] = hex[value & 15]; value >>= 4; } while (value);
    digits[--pos] = 'x';
    digits[--pos] = '0';
    return text(digits + pos);
}

static unsigned zero_bytes(volatile uint8_t *bytes, unsigned n) {
    unsigned zero = 0;
    for (unsigned i = 0; i < n; ++i)
        if (bytes[i] == 0) ++zero;
    return zero;
}

static int heap(void) {
    uintptr_t before = oslab_sys_brk(0);
    if (text("[heap] 初始堆尾 ") || address(before) || text("\n")) return 1;
    volatile uint8_t *bytes = oslab_sbrk(8192);
    if ((uintptr_t)bytes == UINTPTR_MAX) {
        (void)text("[heap] sbrk(8192) 失败\n");
        return 1;
    }
    uintptr_t grown = oslab_sys_brk(0);
    if (text("[heap] 申请起点 ") || address((uintptr_t)bytes) ||
        text("，新堆尾 ") || address(grown) || text("\n")) return 1;
    if ((uintptr_t)bytes != before || grown != before + 8192) return 2;

    unsigned zero = zero_bytes(bytes, 8192);
    bytes[0] = 0x5a;
    bytes[8191] = 0xa5;
    if (text("[heap] 零字节数 ") || number(zero) || text("，写入后首尾读回 ") ||
        number(bytes[0]) || text(" 和 ") || number(bytes[8191]) || text("\n")) return 1;
    if (zero != 8192 || bytes[0] != 0x5a || bytes[8191] != 0xa5) return 3;

    if ((uintptr_t)oslab_sbrk(-8192) != grown || oslab_sys_brk(0) != before)
        return 4;
    bytes = oslab_sbrk(8192);
    if ((uintptr_t)bytes != before || oslab_sys_brk(0) != grown) return 5;
    zero = zero_bytes(bytes, 8192);
    if (text("[heap] 归还后重新申请，零字节数 ") || number(zero) || text("\n")) return 1;
    uintptr_t restored = oslab_sys_brk(before);
    if (text("[heap] 最后堆尾 ") || address(restored) || text("\n")) return 1;
    return zero == 8192 && restored == before ? 0 : 6;
}

static char *append(char *out, const char *value) {
    while (*value) *out++ = *value++;
    return out;
}

static char *append_number(char *out, uint64_t value) {
    char reverse[20];
    unsigned n = 0;
    do { reverse[n++] = (char)('0' + value % 10); value /= 10; } while (value);
    while (n) *out++ = reverse[--n];
    return out;
}

static int progress(const char *mode, const char *role) {
    volatile uint64_t counter = 0;
    for (unsigned step = 0; step < 6; ++step) {
        /* 数到四百万才输出一行。timer 模式不调用 yield。 */
        for (uint64_t i = 0; i < UINT64_C(4000000); ++i) ++counter;
        char line[128];
        char *out = append(line, "[任务 ");
        *out++ = role[0];
        out = append(out, "] ");
        out = append(out, mode);
        out = append(out, " step=");
        out = append_number(out, step);
        out = append(out, " counter=");
        out = append_number(out, counter);
        *out++ = '\n';
        *out = '\0';
        if (text(line)) return 1;
        if (equal(mode, "yield") && oslab_sys_yield() != 0) return 1;
    }
    return 0;
}

static uint64_t ticks(void) {
    uint64_t result;
    __asm__ volatile("rdtime %0" : "=r"(result));
    return result;
}

static int sleeper(void) {
    struct oslab_sys_timespec request = {0, 200000000};
    if (text("[任务 A] sleep 请求 200 毫秒\n")) return 1;
    uint64_t before = ticks();
    int64_t rc = oslab_sys_sleep(&request, NULL);
    uint64_t elapsed = ticks() - before;
    /* B 也在打印，先把一行写全再交给 write。 */
    char line[128];
    char *out = append(line, "[任务 A] sleep 返回，时钟走了 ");
    out = append_number(out, elapsed);
    *append(out, " 拍\n") = '\0';
    if (text(line)) return 1;
    return rc != 0 || elapsed < UINT64_C(2000000);
}

/* A 等按键时，B 频繁让出。若每次切换都推迟串口检查，A 可能要等 B 结束才有回应。 */
static int reader(void) {
    if (text("[任务 A] 请按一个英文字母，不用回车。\n")) return 1;
    uint8_t byte = 0;
    int64_t received = oslab_sys_read(0, &byte, 1);
    if (received != 1) {
        (void)text("[任务 A] 没有读到一个字节，请检查 read 和输入归属。\n");
        return 1;
    }
    char line[96];
    char *out = append(line, "[任务 A] 收到字节 ");
    out = append_number(out, byte);
    *append(out, "\n") = '\0';
    return text(line);
}

static int frequent_yield(void) {
    if (text("[任务 B] 开始反复 yield，持续四秒。\n")) return 1;
    uint64_t start = ticks();
    while (ticks() - start < UINT64_C(40000000)) {
        if (oslab_sys_yield() != 0) return 1;
    }
    return text("[任务 B] 四秒到了。\n");
}

/* 一个任务先发两条再收两条。打印的是接收缓冲区中的字节，能看出 FIFO 顺序。 */
static int fifo(void) {
    int64_t queue = oslab_sys_mq_create();
    if (queue < 0) {
        (void)text("[MQ FIFO] 创建队列失败\n");
        return 1;
    }
    const char payload[] = "AB";
    struct oslab_mq_message outgoing;
    oslab_memset(&outgoing, 0, sizeof(outgoing));
    outgoing.payload_length = 1;
    int failed = 0;
    for (unsigned i = 0; i < sizeof(payload) - 1; ++i) {
        outgoing.payload[0] = (uint8_t)payload[i];
        if (oslab_sys_mq_send((uint64_t)queue, &outgoing) != 0) {
            (void)text("[MQ FIFO] 发送失败\n");
            failed = 1;
            break;
        }
    }
    for (unsigned i = 0; !failed && i < sizeof(payload) - 1; ++i) {
        struct oslab_mq_record incoming;
        oslab_memset(&incoming, 0, sizeof(incoming));
        if (oslab_sys_mq_recv((uint64_t)queue, &incoming) != 0) {
            (void)text("[MQ FIFO] 接收失败\n");
            failed = 1;
        } else if (incoming.kind != OSLAB_MQ_RECORD_KIND_ORDINARY || incoming.payload_length != 1) {
            (void)text("[MQ FIFO] 收到的记录种类或长度有误\n");
            failed = 1;
        } else {
            failed = text("[MQ FIFO] 读回 ") ||
                oslab_sys_write(1, incoming.payload, 1) != 1 || text("\n");
            if (incoming.payload[0] != (uint8_t)payload[i]) {
                (void)text("[MQ FIFO] 字节或到达顺序有误\n");
                failed = 1;
            }
        }
    }
    if (oslab_sys_mq_destroy((uint64_t)queue) != 0) {
        (void)text("[MQ FIFO] 删除队列失败\n");
        return 1;
    }
    return failed;
}

static int message(const char *mode, uint64_t request, uint64_t reply) {
    int receiver = equal(mode, "mq-recv");
    const char *word = receiver ? "pong" : "ping";
    const char *expected = receiver ? "ping" : "pong";
    struct oslab_mq_message outgoing = {.payload_length = 4};
    struct oslab_mq_record incoming;
    oslab_memset(&incoming, 0xa5, sizeof(incoming));
    for (unsigned i = 0; i < 4; ++i) outgoing.payload[i] = (uint8_t)word[i];

    if (receiver) {
        if (text("[MQ 接收者] 等待请求\n")) return 1;
    } else {
        if (text("[MQ 发送者] 发出 ping，等待应答\n")) return 1;
        if (oslab_sys_mq_send(request, &outgoing) != 0) return 1;
    }
    int64_t rc = oslab_sys_mq_recv(receiver ? request : reply, &incoming);
    int valid = rc == 0 && incoming.kind == OSLAB_MQ_RECORD_KIND_ORDINARY &&
                incoming.source_task_id != 0 && incoming.payload_length == 4 &&
                !incoming.completion_status && !incoming.completion_reason &&
                !incoming.reserved_zero;
    for (unsigned i = 0; valid && i < sizeof(incoming.payload); ++i)
        valid = incoming.payload[i] == (i < 4 ? (uint8_t)expected[i] : 0);

    int failed;
    if (valid) {
        char line[128];
        char *out = append(line, receiver ? "[MQ 接收者] 从任务 " : "[MQ 发送者] 从任务 ");
        out = append_number(out, incoming.source_task_id);
        out = append(out, " 收到 ");
        for (unsigned i = 0; i < 4; ++i) *out++ = (char)incoming.payload[i];
        *out++ = '\n';
        *out = '\0';
        failed = text(line);
    } else {
        (void)text(receiver ? "[MQ 接收者] 请检查收到的请求\n" :
                              "[MQ 发送者] 请检查收到的应答\n");
        failed = 1;
    }
    /* 记录内容有错也发出应答，让同伴有机会结束等待。 */
    if (receiver && oslab_sys_mq_send(reply, &outgoing) != 0) return 1;
    return failed;
}

int main(int argc, char **argv) {
    /* 实验六创建的任务没有参数。 */
    if (argc == 0) return heap();
    if (argc == 2 && equal(argv[1], "heap")) return heap();
    if (argc == 2 && equal(argv[1], "mq-fifo")) return fifo();
    if (argc == 3 && length(argv[2]) == 1 &&
        (equal(argv[1], "yield") || equal(argv[1], "timer")))
        return progress(argv[1], argv[2]);
    if (argc == 3 && equal(argv[1], "sleep") && equal(argv[2], "A")) return sleeper();
    if (argc == 3 && equal(argv[1], "read")) {
        if (equal(argv[2], "A")) return reader();
        if (equal(argv[2], "B")) return frequent_yield();
    }
    if (argc == 4 && (equal(argv[1], "mq-recv") || equal(argv[1], "mq-send"))) {
        uint64_t request, reply;
        if (decimal(argv[2], &request) || decimal(argv[3], &reply)) return 2;
        return message(argv[1], request, reply);
    }
    (void)text("services heap | yield A/B | timer A/B | sleep A | read A/B | mq-fifo | mq-recv REQUEST REPLY | mq-send REQUEST REPLY\n");
    return 2;
}
