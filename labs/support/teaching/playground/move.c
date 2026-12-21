/* SPDX-License-Identifier: MIT */
#include "console.h"
#include "oslab/graphics.h"

/* 8×8 个格子组成一幅 64×64 的 BGRA 帧，格子之间留一像素边框。 */
enum { grid = 8, cell = 8, side = grid * cell, goal_x = 6, goal_y = 3 };
static uint8_t picture[side * side * 4];

static int draw(int player_x, int player_y) {
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            uint8_t *p = &picture[4 * (y * side + x)];
            uint32_t rgb = 0x1e3548;
            if (x % cell == 0 || y % cell == 0) rgb = 0x142838;
            else if (x / cell == player_x && y / cell == player_y) rgb = 0x40dce1;
            else if (x / cell == goal_x && y / cell == goal_y) rgb = 0xffce44;
            p[0] = (uint8_t)rgb;
            p[1] = (uint8_t)(rgb >> 8);
            p[2] = (uint8_t)(rgb >> 16);
            p[3] = 255;
        }
    }
    if (oslab_graphics_display_submit(picture, sizeof picture, side, side, 1) != 0) {
        print("提交画面失败，请先在实验十二启动显示服务。\n");
        return 1;
    }
    return 0;
}

int play_move(void) {
    int x = 2, y = 3;
    if (draw(x, y) != 0) return 1;
    print("点一下图形窗口。用方向键把青色方块移到金色格子，按 Esc 可退出。\n");
    for (;;) {
        struct oslab_graphics_event events[16];
        int64_t count = oslab_graphics_input_read(events, 16, 0);
        if (count < 0) {
            print("读取图形窗口的键盘失败。\n");
            return 1;
        }
        for (int64_t i = 0; i < count; ++i) {
            /* 只使用键盘按下；一次按下和一次松开只走一格。 */
            if (events[i].type != 1 || events[i].source != 1 || events[i].value != 1)
                continue;
            int old_x = x, old_y = y;
            switch (events[i].code) {
                case 1: return 0;                                 /* Esc */
                case 103: if (y > 0) --y; break;                  /* 上 */
                case 105: if (x > 0) --x; break;                  /* 左 */
                case 106: if (x + 1 < grid) ++x; break;           /* 右 */
                case 108: if (y + 1 < grid) ++y; break;           /* 下 */
            }
            if (old_x == x && old_y == y) continue;
            if (draw(x, y) != 0) return 1;
            if (x == goal_x && y == goal_y) {
                print("到达金色格子！回到 shell。\n");
                return 0;
            }
        }
        const struct oslab_sys_timespec tick = {0, 20000000};
        if (oslab_sys_sleep(&tick, 0) != 0) {
            print("等待下一次按键时 sleep 失败。\n");
            return 1;
        }
    }
}
