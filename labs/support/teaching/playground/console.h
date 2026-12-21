/* SPDX-License-Identifier: MIT */
#ifndef PLAY_CONSOLE_H
#define PLAY_CONSOLE_H
#include "oslab/string.h"
#include "oslab/syscall.h"

/**
 * @brief 向标准输出发送指定长度的数据。短写时从未发出的第一个字节继续。
 * @param[in] text 调用期间可读的首地址。按字节读取，遇到零也会发送。
 * @param[in] size 要发出的字节数，从 0 到源区可读长度。0 表示不读也不写。
 * @note 不自动换行。写入失败或无法继续前进时直接返回，不报告已发送的字节数。
 */
static inline void print_bytes(const char *text, size_t size) {
    while (size > 0) {
        int64_t sent = oslab_sys_write(1, text, size);
        if (sent <= 0 || (uint64_t)sent > size) return;
        text += sent;
        size -= (size_t)sent;
    }
}

/**
 * @brief 向标准输出发送一个字符串，不追加换行。
 * @param[in] text 非空指针，指向以零结尾的字符串。允许空串，结尾的零不发送。
 * @note 通过 print_bytes() 发送。调用者无法从返回值判断是否全部写完。
 */
static inline void print(const char *text) {
    print_bytes(text, oslab_strlen(text));
}
#endif
