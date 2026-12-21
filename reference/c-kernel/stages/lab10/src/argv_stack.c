/** @file
 * @brief 假定要执行 cat notes。表中第二个指针必须指向新程序栈上的 notes。
 *
 * 设 T 是用户栈顶。两个字符串连同结尾的 NUL 共占十个字节，分别从 T-10、T-6 开始。
 * 五个八字节的表项依次是 2、T-10、T-6、0、0。共需 50 字节，向下对齐后 sp 是 T-64。
 * 指针表和字符串之间因此还隔着 14 字节，不要把这一段填充算进字符串长度。
 */
#include "argv_stack.h"

/**
 * @brief 验证单个参数长度和 UTF-8 编码。允许空串，字符串内部不许出现 NUL。
 * @param s 调用者提供的原始字节，长度为零时允许 NULL。
 * @param n 字节数，不含将来由内核补上的结尾零字节。
 * @return 长度在限制内且每个码点都有效时返回 true。
 */
bool valid_argument(const uint8_t *s, size_t n) {
    if (n > OSLAB_USER_ARG_BYTES_MAX || (n && !s))
        return false;
    /* 每轮消费一个码点。i 指向下一个尚未读取的字节。 */
    for (size_t i = 0; i < n;) {
        uint32_t c = s[i++], minimum = 0;
        unsigned more = 0;
        if (!c)
            return false;
        if (c < 128)
            continue;
        /* 首字节给出续字节数和码点的高几位。minimum 记录这种长度能表示的最小合法码点。 */
        if (c >= 0xc2 && c <= 0xdf) {
            more = 1;
            c &= 31;
            minimum = 0x80;
        } else if (c >= 0xe0 && c <= 0xef) {
            more = 2;
            c &= 15;
            minimum = 0x800;
        } else if (c >= 0xf0 && c <= 0xf4) {
            more = 3;
            c &= 7;
            minimum = 0x10000;
        } else
            return false;
        /* 必须把这一组续字节全部读完。先查剩余长度，再逐个取出 10xxxxxx 的低六位。 */
        if (n - i < more)
            return false;
        while (more--) {
            uint32_t b = s[i++];
            if ((b & 0xc0) != 0x80)
                return false;
            c = (c << 6) | (b & 63);
        }
        /* 排除过长编码、超出 Unicode 的值和代理码点。 */
        if (c < minimum || c > 0x10ffff || (c >= 0xd800 && c <= 0xdfff))
            return false;
    }
    return true;
}

/**
 * @brief 在内核里暂存最多 35 个八字节的表项，等栈页就绪再复制字符串。
 * @param frame 可写的临时布局，成功后保存入口 sp 和指针表。
 * @param argc 参数个数，可以为 0，至多 OSLAB_USER_ARGC_MAX 个。
 * @param args 按 argv 顺序提供的参数数组。非空时要保留到 stack_write 结束。
 * @return 各项及总大小均符合限制时返回 true。失败时不能使用部分填好的布局。
 */
bool stack_layout(struct initial_stack *frame, size_t argc, const struct oslab_argument *args) {
    if (argc > OSLAB_USER_ARGC_MAX || (argc && !args))
        return false;

    memset(frame, 0, sizeof(*frame));
    frame->words[0] = argc;
    uint64_t cursor = USER_STACK_TOP;
    /* 从末项向下放，每项多留一字节给 NUL。倒着分配空间，表中仍按原先次序排列。 */
    for (size_t i = argc; i--;) {
        if (!valid_argument(args[i].bytes, args[i].length))
            return false;
        cursor -= args[i].length + 1;
        frame->words[i + 1] = cursor;
    }
    /* 总字节限制包含每个结尾零字节，指针表和对齐空隙另按整个栈帧的上限检查。 */
    if (USER_STACK_TOP - cursor > OSLAB_USER_ARG_TOTAL_BYTES_MAX)
        return false;

    /* 最后两个空指针已清零。再把 sp 向下对齐，可能在指针表和字符串之间留出空隙。 */
    frame->sp = (cursor - (argc + 3) * sizeof(uint64_t)) & ~UINT64_C(15);
    return USER_STACK_TOP - frame->sp <= OSLAB_SPAWN_MAXIMUM_INITIAL_FRAME_BYTES;
}

/**
 * @brief 在全零的用户栈上先写指针表，再填各个字符串。
 * @param space 已经建立可写用户栈的空间。
 * @param frame 由 stack_layout 成功算出的地址和表项。
 * @param args 计算布局时那组参数，字节和长度须保持不变。
 * @return 成功返回 0。遇到第一个复制错误就停止，返回负值，由装载者回收整个未完成的空间。
 */
int stack_write(Space *space, const struct initial_stack *frame, const struct oslab_argument *args) {
    size_t argc = frame->words[0];
    int rc = user_copy_out(space, frame->sp, frame->words, (argc + 3) * sizeof(uint64_t));
    /* 栈刚按零页建立。每个字符串末尾留出的那个字节已经是 NUL，空串也占一字节。 */
    for (size_t i = 0; i < argc && !rc; ++i)
        rc = user_copy_out(space, frame->words[i + 1], args[i].bytes, args[i].length);
    return rc;
}
