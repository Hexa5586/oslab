/** @file
 * @brief 内核没有链接宿主的 C 库，这四个符号也可能由编译器直接引用。
 *
 * 调用前要检查地址和访问权限。这里拿到的应当是已经映射的内核地址。
 */
#include <oslab/framework.h>

/**
 * @brief 把同一个字节重复写入连续的内核内存。
 * @param destination 至少可以写入 bytes 字节的内核地址。
 * @param value 填充值，只用转换为 unsigned char 后的低八位。
 * @param bytes 要填写的字节数，传 0 不访问数据。
 * @return 原始 destination 指针，便于调用者继续使用同一缓冲区。
 */
void *memset(void *destination, int value, size_t bytes)
{
    unsigned char *cursor = destination;
    /* 在循环外做一次窄化。例如传入 -1 时，每个字节都写成 0xff。 */
    const unsigned char byte = (unsigned char)value;
    for (size_t i = 0; i < bytes; ++i) cursor[i] = byte;
    return destination;
}

/**
 * @brief 在两段不重叠的内核缓冲区之间复制数据。
 * @param destination 可写的内核目的区，至少有 bytes 字节。
 * @param source 可读的内核源区，可能和目的区重叠时应调用 memmove。
 * @param bytes 要复制的字节数，传 0 不读写，遇到零字节也不提前停止。
 * @return 原始 destination 指针。
 */
void *memcpy(void *destination, const void *source, size_t bytes)
{
    unsigned char *out = destination;
    const unsigned char *in = source;
    /* 既然区间互不重叠，就可以始终从低到高复制，也不要求两端按机器字对齐。 */
    for (size_t i = 0; i < bytes; ++i) out[i] = in[i];
    return destination;
}

/**
 * @brief 按相对位置选择复制方向，允许源区和目的区重叠。
 * @param destination 可写 bytes 字节的内核目的区。
 * @param source 可读 bytes 字节的内核源区，可以与目的区同址。
 * @param bytes 复制的字节数，传 0 不读写数据。
 * @return 原始 destination 指针，内容与复制前的源区相同。
 */
void *memmove(void *destination, const void *source, size_t bytes)
{
    unsigned char *out = destination;
    const unsigned char *in = source;

    /* 左移时先搬首字节，右移时先搬末字节。这样即使区间重叠，
     * 下一次要读的源字节也还没有被覆盖。 */
    if ((uintptr_t)out < (uintptr_t)in) {
        for (size_t i = 0; i < bytes; ++i) out[i] = in[i];
    } else if ((uintptr_t)out > (uintptr_t)in) {
        /* 从 bytes 开始，只有 i 非零才读写 i - 1，空区间不会发生无符号下溢。 */
        for (size_t i = bytes; i != 0; --i) out[i - 1] = in[i - 1];
    }
    return destination;
}

/**
 * @brief 按无符号字节的先后顺序比较两段内核数据。
 * @param left 作为比较左侧的可读内核缓冲区。
 * @param right 作为比较右侧的可读内核缓冲区。
 * @param bytes 两侧均可读的比较长度，按字节计，可以包含零字节。
 * @return 相等或长度为零时返回 0。否则返回首对不同字节的左值减右值，负数表示左侧较小。
 */
int memcmp(const void *left, const void *right, size_t bytes)
{
    const unsigned char *a = left, *b = right;
    /* 一旦发现不同就返回。先把两字节扩为 int，才能保留负的差值。 */
    for (size_t i = 0; i < bytes; ++i)
        if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    return 0;
}
