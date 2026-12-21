/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_FILE_H
#define OSLAB_FILE_H

#include <stdint.h>
#include "oslab_abi.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief 在用户程序里先检查 MiniFS 文件名，便于在发起系统调用前提示用户。
 * @param[in] name 名称首地址，首字节须为 ASCII 字母或数字，后面还可用点、下划线和短横线。
 * @param[in] length 名称的实际字节数，1 到 48，不含 NUL。名称区分大小写。
 * @return 合法返回 1，空指针、长度越界或字符无效返回 0。系统调用仍会重新检查。
 */
static inline int oslab_valid_file_name(const char *name, uint64_t length) {
  if (!name || !length || length > OSLAB_MINIFS_NAME_BYTES) return 0;
  for (uint64_t i = 0; i < length; ++i) {
    unsigned char c = (unsigned char)name[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9')) continue;
    if (i == 0 || (c != '.' && c != '_' && c != '-')) return 0;
  }
  return 1;
}

/**
 * @brief 在当前 MiniFS 中建立一个空文件。
 * @param[in] name 遵守 MiniFS 命名规则的文件名，区分大小写，首字符为 ASCII 字母或数字，后面还可有点、下划线和短横线。
 * @param[in] name_length 名称字节数，1 到 48，不含 NUL。
 * @return 成功返回 0，重名返回 `-17`，没有可用的普通槽返回 `-28`。失败不改文件系统。
 */
int64_t oslab_sys_file_create(const char *name, uint64_t name_length);
/**
 * @brief 删除当前 MiniFS 中的一个文件，保留底层数据槽的偏移和容量。
 * @param[in] name 符合 MiniFS 命名规则的文件名，区分大小写。
 * @param[in] name_length 名称字节数，1 到 48，不含 NUL。
 * @return 成功返回 0，找不到文件返回 `-2`，其他失败也返回负错误码。
 */
int64_t oslab_sys_file_delete(const char *name, uint64_t name_length);
/**
 * @brief 整文件读取。文件中间的零字节同样复制，不追加字符串结束符。
 * @param[in] name 符合 MiniFS 命名规则的文件名，区分大小写。
 * @param[in] name_length 名称字节数，1 到 48，不含 NUL。
 * @param[out] buffer 用户可写区，成功时写入文件的全部内容。空文件不访问该指针。
 * @param[in] capacity 目标可容纳的字节数，至少等于实际文件长度。空文件可传 0。
 * @return 成功返回文件字节数。容量不足返回 `-90`，找不到文件返回 `-2`。失败不写入缓冲区。
 */
int64_t oslab_sys_file_read(const char *name, uint64_t name_length,
                            void *buffer, uint64_t capacity);
/**
 * @brief 覆盖已有文件的全部内容。较短的新内容会使文件变短。
 * @param[in] name 符合 MiniFS 命名规则的文件名，区分大小写。
 * @param[in] name_length 名称字节数，1 到 48，不含 NUL。
 * @param[in] buffer 用户可读区，前 `length` 字节是完整的新内容，允许包含零字节。
 * @param[in] length 新文件长度，从 0 到该文件的数据槽容量。0 表示清空文件，此时不访问数据指针。
 * @return 成功返回 0。超过槽容量返回 `-27`，不存在返回 `-2`，其他失败也返回负错误码。失败时原长度和内容不变。
 */
int64_t oslab_sys_file_write(const char *name, uint64_t name_length,
                             const void *buffer, uint64_t length);

/**
 * @brief 选做。从指定槽开始，按槽号递增顺序跳过空项，读出一个文件的信息。
 * @param[in] cursor 首次传 0。之后传上次的正返回值，范围为 0 到当前镜像的项数，含两端。
 * @param[out] out 能容纳一条 56 字节记录的可写地址。只有返回正数时才写入。
 * @return 找到时返回该文件槽号加 1。到末尾返回 0。游标越界返回 `-22`，
 *         未挂载返回 `-2`。需要写入时，末地址溢出返回 `-75`，输出区不可写返回 `-14`。
 *         未实现此调用返回 `-38`。
 */
int64_t oslab_sys_file_next(uint64_t cursor, struct oslab_file_info *out);
/**
 * @brief 选做。按名称查询文件的实际长度和完整名称，不读取文件内容。
 * @param[in] name 符合 MiniFS 命名规则的文件名，区分大小写。
 * @param[in] name_length 名称字节数，1 到 48，不含 NUL。
 * @param[out] out 能容纳一条 56 字节记录的可写地址。失败时原样保留。
 * @return 成功返回 0。未挂载或文件不存在返回 `-2`。需要写入时，末地址溢出返回 `-75`，
 *         输出区不可写返回 `-14`。未实现此调用返回 `-38`，其他错误也返回负数。
 */
int64_t oslab_sys_file_stat(const char *name, uint64_t name_length,
                            struct oslab_file_info *out);
/**
 * @brief 选做。给已有文件改名，保留原槽、长度和内容。不会覆盖另一个文件。
 * @param[in] old_name 原文件名，区分大小写。
 * @param[in] old_length 原名称字节数，1 到 48，不含 NUL。
 * @param[in] new_name 新文件名，和原名都须符合 MiniFS 命名规则。
 * @param[in] new_length 新名称字节数，1 到 48，不含 NUL。
 * @return 成功返回 0，包括已有文件改为原名。未挂载或源文件不存在返回 `-2`，
 *         目标已被其他文件使用返回 `-17`。未实现此调用返回 `-38`。失败不修改文件系统。
 */
int64_t oslab_sys_file_rename(const char *old_name, uint64_t old_length,
                              const char *new_name, uint64_t new_length);

#ifdef __cplusplus
}
#endif

#endif
