/* SPDX-License-Identifier: MIT */
#include "oslab/output.h"

enum { COUNT = 7 };

/* 一盏灯用一个字节表示，1 是亮，0 是灭。两端各只有一个邻居。 */
static void press(int lights[COUNT], int i) {
  if (i > 0) lights[i - 1] ^= 1;
  lights[i] ^= 1;
  if (i + 1 < COUNT) lights[i + 1] ^= 1;
}

/* 灯号从 1 开始，数组下标从 0 开始。每盏灯后面留一列空格。 */
static int show(const int lights[COUNT]) {
  char row[2 * COUNT];
  for (int i = 0; i < COUNT; ++i) {
    row[2 * i] = lights[i] ? '*' : '.';
    row[2 * i + 1] = ' ';
  }
  row[sizeof(row) - 1] = '\n';
  return oslab_write_text("1 2 3 4 5 6 7\n") && oslab_write_all(row, sizeof(row));
}

/* 返回一个按键，多键或非法输入返回 '?'，读写失败返回 -1。
 * 即使读到了 q 也等这一行结束，避免把回车留给 shell。
 * 空行直接略过，CRLF 中的 LF 也就不会多走一步。 */
static int read_key(void) {
  int key = 0;
  for (;;) {
    char ch;
    if (oslab_sys_read(0, &ch, 1) != 1) return -1;
    if (ch == '\r' || ch == '\n') {
      if (!key) continue;
      return oslab_write_text("\n") ? key : -1;
    }
    /* 只回显游戏按键，避免把方向键的控制字节再发给终端。 */
    if (ch != 'q' && (ch < '1' || ch > '7')) ch = '?';
    key = key ? '?' : ch;
    if (!oslab_write_all(&ch, 1)) return -1;
  }
}

int main(void) {
  int lights[COUNT] = {0, 1, 0, 1, 0, 1, 0};
  if (!oslab_write_text("夜班点灯  * 亮  . 灭\n"
                        "选一盏灯，它和相邻的灯一起翻转。试着让七盏灯全亮！\n"
                        "输入灯号后回车，输入 q 后回车退出。\n")) return 1;

  for (;;) {
    if (!show(lights)) return 1;
    int lit = 0;
    for (int i = 0; i < COUNT; ++i) lit += lights[i];
    if (lit == COUNT) return oslab_write_text("七盏灯全亮，通关！\n") ? 0 : 1;

    if (!oslab_write_text("灯号> ")) return 1;
    int key = read_key();
    if (key < 0) return 1;
    if (key == 'q') return 0;
    if (key == '?') {
      if (!oslab_write_text("一次只输入一个灯号（1 到 7）或 q。\n")) return 1;
      continue;
    }
    press(lights, key - '1');
  }
}
