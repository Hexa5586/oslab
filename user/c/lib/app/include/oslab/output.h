/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_OUTPUT_H
#define OSLAB_OUTPUT_H

#include "oslab/string.h"
#include "oslab/syscall.h"
#include "oslab/syscall_contract.h"

/**
 * @brief 把一段数据写到标准输出。一次只写出一部分时从剩余部分继续。
 * @param[in] buffer 可读区的首地址，允许包含零字节。
 * @param[in] length 字节数，从 0 到可读区长度。传 0 直接成功，不读取数据。
 * @return 全部写完返回 1。无法继续或底层返回的长度不合理时返回 0，之前可能已经写出一部分。
 */
static inline int oslab_write_all(const void *buffer, uint64_t length) {
  const uint8_t *bytes = (const uint8_t *)buffer;
  while (length != 0) {
    int64_t written = oslab_sys_write(OSLAB_CONTRACT_STDOUT_FD, bytes, length);
    if (written <= 0 || (uint64_t)written > length) return 0;
    bytes += written;
    length -= (uint64_t)written;
  }
  return 1;
}

/**
 * @brief 把以 NUL 结尾的文字写到标准输出，不发送结尾的 NUL。
 * @param[in] text 非空指针，从这里一直可读到第一个 NUL。允许空串。含零字节的数据改用 oslab_write_all()。
 * @return 全部写完返回 1，无法继续返回 0。
 */
static inline int oslab_write_text(const char *text) {
  return oslab_write_all(text, oslab_strlen(text));
}

#endif
