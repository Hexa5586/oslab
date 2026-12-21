/** @file
 * @brief 内核没有链接宿主的 C 库，这四个符号也可能由编译器直接引用。
 *
 * 调用前要检查地址和访问权限。这里拿到的应当是已经映射的内核地址。
 */
#include <oslab/framework.h>

void *memset(void *destination, int value, size_t bytes)
{
    unsigned char *cursor = destination;
    const unsigned char byte = (unsigned char)value;
    for (size_t i = 0; i < bytes; ++i) cursor[i] = byte;
    return destination;
}

void *memcpy(void *destination, const void *source, size_t bytes)
{
    unsigned char *out = destination;
    const unsigned char *in = source;
    for (size_t i = 0; i < bytes; ++i) out[i] = in[i];
    return destination;
}

void *memmove(void *destination, const void *source, size_t bytes)
{
    unsigned char *out = destination;
    const unsigned char *in = source;

    /* 左移时先搬首字节，右移时先搬末字节。这样即使区间重叠，
     * 下一次要读的源字节也还没有被覆盖。 */
    if ((uintptr_t)out < (uintptr_t)in) {
        for (size_t i = 0; i < bytes; ++i) out[i] = in[i];
    } else if ((uintptr_t)out > (uintptr_t)in) {
        for (size_t i = bytes; i != 0; --i) out[i - 1] = in[i - 1];
    }
    return destination;
}

int memcmp(const void *left, const void *right, size_t bytes)
{
    const unsigned char *a = left, *b = right;
    for (size_t i = 0; i < bytes; ++i)
        if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    return 0;
}
