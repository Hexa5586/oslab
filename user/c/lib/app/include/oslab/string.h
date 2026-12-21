/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_STRING_H
#define OSLAB_STRING_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 复制两个互不重叠的字节区间。
 * @param[out] destination 可写目的区首地址。区间可能重叠时用 oslab_memmove()。
 * @param[in] source 可读源区首地址。
 * @param[in] length 复制的字节数，从 0 到两区长度的较小值。0 表示不复制。
 * @return 原目的地址 `destination`。
 */
void *oslab_memcpy(void *destination, const void *source, size_t length);
/**
 * @brief 在两个可以重叠的区间之间复制字节。
 * @param[out] destination 可写目的区首地址，可以指向源区内部。
 * @param[in] source 可读源区首地址，以复制前的内容为准。
 * @param[in] length 复制的字节数，从 0 到两区长度的较小值。0 表示不复制。
 * @return 原目的地址 `destination`。
 */
void *oslab_memmove(void *destination, const void *source, size_t length);
/**
 * @brief 给一段用户内存逐字节填入相同的值。
 * @param[out] destination 可写目的区首地址。
 * @param[in] value 取低 8 位作为填充值。例如传 0 清零，传 -1 填成 255。
 * @param[in] length 要写的字节数，从 0 到目标区的实际长度。0 表示不写。
 * @return 原目的地址 `destination`。
 */
void *oslab_memset(void *destination, int value, size_t length);
/**
 * @brief 按无符号字节顺序比较两段内存。遇到零字节也继续。
 * @param[in] left 第一段可读内存的首地址。
 * @param[in] right 第二段可读内存的首地址。
 * @param[in] length 比较的字节数，从 0 到两区长度的较小值。
 * @return 相等或长度为 0 时返回 0。第一处不同的字节中，左边小返回 -1，左边大返回 1。
 */
int oslab_memcmp(const void *left, const void *right, size_t length);
/**
 * @brief 读取 C 字符串的字节长度。
 * @param[in] string 非空指针，从这里一直可读到第一个 NUL。允许空串。
 * @return 第一个 NUL 之前的字节数，不含 NUL。空串返回 0。
 */
size_t oslab_strlen(const char *string);
/**
 * @brief 按无符号字节顺序比较两个 C 字符串。
 * @param[in] left 第一个非空字符串指针，须可读到首个 NUL。允许空串。
 * @param[in] right 第二个非空字符串指针，须可读到首个 NUL。允许空串。
 * @return 相等返回 0，左边小返回 -1，左边大返回 1。一个是另一个的前缀时，短的较小。
 */
int oslab_strcmp(const char *left, const char *right);

#ifdef __cplusplus
}
#endif

#endif
