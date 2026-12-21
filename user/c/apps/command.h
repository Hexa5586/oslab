/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_COMMAND_H
#define OSLAB_COMMAND_H

#include <stdbool.h>
#include "oslab/file.h"
#include "oslab/output.h"

/** 打印一行用法并返回 2。syntax 是包含命令名、不含换行的字符串。 */
int usage(const char *syntax);

/** 将文件调用的负错误码解释给用户。command 是命令名，返回退出值 1。 */
int file_error(const char *command, int64_t error);

/** 读取一个普通槽大小以内的文件。返回有效字节数，失败时打印原因并返回负数。 */
int64_t read_file(const char *command, const char *name);
extern uint8_t file_bytes[OSLAB_MINIFS_SLOT_SIZE];

/** 将非空十进制数字串解析为 0 到 limit（含），失败不改写 *out。 */
bool parse_count(const char *text, uint32_t limit, uint32_t *out);

/** 输出十进制非负整数，不加前导零或换行。写完返回 true。 */
bool print_count(uint64_t number);

/** 写出一条查询结果。long_form 为真时在文件名前加字节数。写完返回 true。 */
bool print_info(const struct oslab_file_info *info, bool long_form);

#endif
