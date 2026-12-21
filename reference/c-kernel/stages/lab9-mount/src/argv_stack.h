/** @file
 * @brief 先在内核里算出指针表。用户栈就绪后，按表中每项的地址填入相应字符串。
 */
#ifndef REFERENCE_ARGV_STACK_H
#define REFERENCE_ARGV_STACK_H
#include "memory.h"

/** @brief 暂存在内核中的用户栈布局。只记录地址和指针表，参数本身仍由调用者保管。 */
struct initial_stack {
    uint64_t sp;  /**< 用户入口的栈指针，指向 argc，按 16 字节对齐。 */
    uint64_t words[OSLAB_USER_ARGC_MAX + 3];  /**< argc、各个指针、argv 和 envp 的两个结束标志。 */
};

/**
 * @brief 检查一个参数的内容，不把结尾 NUL 计入输入。
 * @param s 参数字节的内核地址，空串可传 NULL。
 * @param n 字节数，上限为 OSLAB_USER_ARG_BYTES_MAX。
 * @return 空串或长度合规且不含 NUL 的合法 UTF-8 返回 true。
 */
bool valid_argument(const uint8_t *s, size_t n);

/**
 * @brief 根据参数长度安排栈上的用户地址，尚不写用户页。
 * @param frame 可写的布局记录，仅在成功后可用于 stack_write。
 * @param argc 参数个数，从 0 到 OSLAB_USER_ARGC_MAX。
 * @param args 包含 argc 项的内核数组，参数个数为零时可传 NULL。
 * @return 内容合法并且字符串、指针表和对齐填充满足限制时返回 true。
 */
bool stack_layout(struct initial_stack *frame, size_t argc, const struct oslab_argument *args);

/**
 * @brief 将已核对的布局写入新建的零栈页。
 * @param space 已映射可写用户栈的目标空间。
 * @param frame 由 stack_layout 生成的有效布局。
 * @param args 与计算布局时相同且内容仍有效的参数数组。
 * @return 成功返回 0。复制失败返回负错误码，已写部分由装载者随整个空间回收。
 */
int stack_write(Space *space, const struct initial_stack *frame, const struct oslab_argument *args);
#endif
