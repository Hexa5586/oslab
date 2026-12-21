/* SPDX-License-Identifier: MIT */
/* 这些活动共享一个普通用户程序，shell 把命令的第二个单词交给 argv[1]。 */
#include "console.h"
#include "oslab/file.h"
#include "oslab_abi.h"

int play_move(void);

static int countdown(const char *argument) {
    char digit = '3';
    if (argument) {
        if (oslab_strlen(argument) != 1 || argument[0] < '1' || argument[0] > '9') {
            print("请输入 1 到 9 之间的秒数，例如 play count 5。\n");
            return 1;
        }
        digit = argument[0];
    }
    const struct oslab_sys_timespec second = {1, 0};
    for (; digit >= '1'; --digit) {
        print_bytes(&digit, 1);
        print("…\n");
        if (oslab_sys_sleep(&second, 0) != 0) {
            print("sleep 未能完成本次倒计时。\n");
            return 1;
        }
    }
    print("时间到！\n");
    return 0;
}

/* 串口给的是字节。回显、退格和回车交卷都由这个前台程序自己处理。 */
static int read_answer(char answer[4]) {
    size_t used = 0;
    for (;;) {
        char ch;
        if (oslab_sys_read(0, &ch, 1) != 1) {
            print("串口读取中断。\n");
            return -1;
        }
        if (ch == '\r' || ch == '\n') {
            if (used == 0) continue;
            print("\n");
            answer[used] = '\0';
            return 0;
        }
        if (ch == '\b' || ch == 127) {
            if (used > 0) {
                --used;
                print("\b \b");
            }
        } else if (((ch >= '0' && ch <= '9') || ch == 'q') && used < 3) {
            answer[used++] = ch;
            print_bytes(&ch, 1);
        }
    }
}

static int quiz(void) {
    static const struct { const char *question; const char *answer; } rounds[] = {
        {"7 + 5 = ", "12"}, {"6 x 8 = ", "48"}, {"31 - 14 = ", "17"}
    };
    char score = '0';
    print("来做三道口算吧。输入数字后按回车，输入 q 回车可提前离开。\n");
    for (unsigned i = 0; i < sizeof rounds / sizeof rounds[0]; ++i) {
        char answer[4];
        print(rounds[i].question);
        if (read_answer(answer) != 0) return 1;
        if (oslab_strcmp(answer, "q") == 0) return 0;
        if (oslab_strcmp(answer, rounds[i].answer) == 0) {
            ++score;
            print("答对了！\n");
        } else {
            print("这道题的答案是 ");
            print(rounds[i].answer);
            print("。\n");
        }
    }
    print("这次答对了 ");
    print_bytes(&score, 1);
    print(" / 3 题。\n");
    return 0;
}

static int note(int argc, char **argv) {
    static const char name[] = "play-note";
    char bytes[256];
    if (argc == 2) {
        int64_t size = oslab_sys_file_read(name, sizeof name - 1, bytes, sizeof bytes);
        if (size == -OSLAB_ENOENT) {
            print("便签还是空的。试试 play note hello kernel。\n");
            return 0;
        }
        if (size < 0) {
            print("读不到便签，较长的文件可以用 cat play-note 查看。\n");
            return 1;
        }
        print_bytes(bytes, (size_t)size);
        return 0;
    }
    size_t used = 0;
    for (int i = 2; i < argc; ++i) {
        size_t length = oslab_strlen(argv[i]);
        if (used + length + 1 > sizeof bytes) {
            print("这张便签最多写 255 字节。\n");
            return 1;
        }
        oslab_memcpy(bytes + used, argv[i], length);
        used += length;
        bytes[used++] = (i + 1 == argc) ? '\n' : ' ';
    }
    int64_t created = oslab_sys_file_create(name, sizeof name - 1);
    if (created != 0 && created != -OSLAB_EEXIST) {
        print("创建 play-note 失败，请检查是否还有空文件槽。\n");
        return 1;
    }
    if (oslab_sys_file_write(name, sizeof name - 1, bytes, used) != 0) {
        if (created == 0) (void)oslab_sys_file_delete(name, sizeof name - 1);
        print("写入 play-note 失败。\n");
        return 1;
    }
    print("已保存到 play-note，回到 shell 后也能用 cat 打开。\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 1 || (argc == 2 && oslab_strcmp(argv[1], "help") == 0)) {
        print("等提示符回来，挑一条试试。\n"
              "  play count 3     每隔一秒报一个数\n"
              "  play quiz        在串口回答三道口算题\n"
              "  play note hello  写便签，另用 play note 读回来\n"
              "  play move        用方向键走到金色格子（实验十二）\n");
        return 0;
    }
    if (argc >= 2) {
        if (argc <= 3 && oslab_strcmp(argv[1], "count") == 0)
            return countdown(argc == 3 ? argv[2] : 0);
        if (argc == 2 && oslab_strcmp(argv[1], "quiz") == 0) return quiz();
        if (oslab_strcmp(argv[1], "note") == 0) return note(argc, argv);
        if (argc == 2 && oslab_strcmp(argv[1], "move") == 0) return play_move();
    }
    print("请用 play help 查看玩法。\n");
    return 1;
}
