/* SPDX-License-Identifier: MIT */
/* 用同一张蓝图分两次试验。第一次只提交一帧，第二次接收按键。 */
#ifndef OSLAB_ENABLE_GRAPHICS_V1
#define OSLAB_ENABLE_GRAPHICS_V1
#endif
#include <stddef.h>
#include <stdint.h>
#include "oslab/graphics.h"
#include "oslab/syscall.h"

static uint8_t pixels[64 * 64 * 4];
static struct oslab_graphics_event events[16];

static int text(const char *s) {
    uint64_t n = 0, sent = 0;
    while (s[n]) ++n;
    while (sent < n) {
        int64_t rc = oslab_sys_write(1, s + sent, n - sent);
        if (rc <= 0 || (uint64_t)rc > n - sent) return 1;
        sent += (uint64_t)rc;
    }
    return 0;
}
static int number(uint64_t value) {
    char out[21];
    unsigned p = 20;
    out[p] = '\0';
    do { out[--p] = (char)('0' + value % 10); value /= 10; } while (value);
    return text(out + p);
}
static int print_event(const struct oslab_graphics_event *e) {
    int failed = text("event type=") || number(e->type) ||
        text(" code=") || number(e->code) || text(" value=");
    int64_t value = e->value;
    if (value < 0) { failed |= text("-"); value = -value; }
    return failed || number((uint64_t)value) || text(" source=") ||
        number(e->source) || text(" flags=") || number(e->flags) ||
        text(" sequence=") || number(e->sequence) || text("\n");
}
static int input_error(void) {
    (void)text("input_read 失败，errno=");
    (void)number((uint64_t)oslab_graphics_errno);
    (void)text("\n");
    return 1;
}

int main(int argc, char **argv) {
    int frame_only = 0;
    if (argc == 2) {
        const char *s = argv[1];
        frame_only = s[0] == 'f' && s[1] == 'r' && s[2] == 'a' &&
                     s[3] == 'm' && s[4] == 'e' && s[5] == '\0';
    }
    for (size_t i = 0; i < sizeof pixels; i += 4) {
        pixels[i] = 255; pixels[i + 1] = 0;
        pixels[i + 2] = 0; pixels[i + 3] = 255;
    }
    if (oslab_graphics_display_submit(pixels, sizeof pixels, 64, 64, 1) != 0) {
        (void)text("display_submit 失败，errno=");
        (void)number((uint64_t)oslab_graphics_errno);
        (void)text("\n");
        return 1;
    }
    /* 即使马上 exit，也让编译器保留这次写入。 */
    volatile uint8_t *original = pixels;
    for (size_t i = 0; i < sizeof pixels; i += 4) {
        original[i] = 0;
        original[i + 2] = 255;
    }
    if (text("已提交 64 × 64 的蓝色画面。原数组已改成红色，未再次提交。\n")) return 1;
    if (frame_only) return 0;
    if (text("请在图形窗口里按下 A 再松开。按 Esc 可以提前退出。\n")) return 1;

    uint8_t *sentinel = (uint8_t *)events;
    for (size_t i = 0; i < sizeof events; ++i) sentinel[i] = 0xa5;
    int64_t count = oslab_graphics_input_read(events, 16, 0);
    if (count < 0) return input_error();
    if (count > 16) { (void)text("返回的记录数超过了缓冲区容量。\n"); return 1; }
    if (text("首次读取记录数=") || number((uint64_t)count)) return 1;
    if (count == 0) {
        unsigned unchanged = 1;
        for (size_t i = 0; i < sizeof events; ++i)
            if (sentinel[i] != 0xa5) unchanged = 0;
        if (text("，缓冲区未改动=") || number(unchanged)) return 1;
        if (!unchanged) { (void)text("\n"); return 1; }
    }
    if (text("\n")) return 1;
    unsigned pressed = 0, confirmed = 0, released = 0;
    for (unsigned round = 0; round < 3000; ++round) {
        for (int64_t i = 0; i < count; ++i) {
            const struct oslab_graphics_event *e = &events[i];
            if (print_event(e)) return 1;
            if (e->type == OSLAB_GRAPHICS_INPUT_OVERFLOW_TYPE) {
                pressed = confirmed = released = 0;
                if (text("输入队列已满，请再按一次 A 并松开。\n")) return 1;
                continue;
            }
            if (e->type == 1 && e->source == 1 && e->code == 1 && e->value == 1) {
                (void)text("收到了 Esc。\n");
                return 0;
            }
            if (e->type == 1 && e->source == 1 && e->code == 30) {
                if (e->value == 1) pressed = 1;
                if (e->value == 0 && confirmed) released = 1;
            }
            if (e->source == 1 && e->type == 0 && e->code == 0) {
                if (pressed) confirmed = 1;
                if (released) {
                    (void)text("收到了 A 的按下和释放。\n");
                    return 0;
                }
            }
        }
        if (round + 1 == 3000) break;
        const struct oslab_sys_timespec pause = {0, 10000000};
        if (oslab_sys_sleep(&pause, NULL) != 0) {
            (void)text("sleep 失败，停止等待。\n");
            return 1;
        }
        count = oslab_graphics_input_read(events, 16, 0);
        if (count < 0) return input_error();
        if (count > 16) { (void)text("返回的记录数超过了缓冲区容量。\n"); return 1; }
    }
    (void)text("已查询 3000 次，还没收到 A 的按下和释放。\n");
    return 2;
}
