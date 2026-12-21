/* SPDX-License-Identifier: MIT */
#ifndef OSLAB_SHELL_PARSER_H
#define OSLAB_SHELL_PARSER_H

#include <stdint.h>
#include "oslab_abi.h"

#define OSLAB_SHELL_LINE_BYTES OSLAB_SPAWN_MAXIMUM_AGGREGATE_ARGUMENT_BYTES_INCLUDING_NULS
#define OSLAB_SHELL_ARGUMENT_SLOTS (OSLAB_SPAWN_MAXIMUM_ARGC_INCLUDING_ARGV0 - 1U)

enum oslab_shell_result {
  OSLAB_SHELL_EMPTY = 0,
  OSLAB_SHELL_SPAWN = 1,
  OSLAB_SHELL_EXIT = 2,
  OSLAB_SHELL_TOO_LONG = -1,
  OSLAB_SHELL_SYNTAX = -2,
  OSLAB_SHELL_BAD_NAME = -3,
  OSLAB_SHELL_TOO_MANY_ARGS = -4,
  OSLAB_SHELL_ARG_TOO_LONG = -5,
  OSLAB_SHELL_ARG_BYTES = -6,
  OSLAB_SHELL_EXIT_ARGS = -7,
  OSLAB_SHELL_BAD_INPUT = -8,
};

/* 调用者填好 line 的前 length 字节，可以保留末尾的 LF 或 CRLF。
 * 成功时用 NUL 就地分词。program_name 指向第一个词，arguments 从第二个词开始。
 * 失败时保留原行，清空上次的解析结果。 */
struct oslab_shell_command {
  char line[OSLAB_SHELL_LINE_BYTES];
  const char *program_name;
  uint64_t program_name_length;
  struct oslab_spawn_arg arguments[OSLAB_SHELL_ARGUMENT_SLOTS];
  uint64_t argument_count;
};

enum oslab_shell_result oslab_shell_parse(struct oslab_shell_command *command,
                                         uint64_t length);

#endif
