/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "oslab/file.h"
#include "oslab/shell_parser.h"

_Static_assert(OSLAB_SHELL_ARGUMENT_SLOTS > 0, "spawn argc must include argv0");

static int space(unsigned char c) {
  return c == ' ' || c == '\t' || c == '\v' || c == '\f';
}

static int reserved(unsigned char c) {
  switch (c) {
    case '\'': case '"': case '\\': case '*': case '?': case '[': case ']':
    case '$': case '`': case ';': case '|': case '<': case '>': case '&':
    case '(': case ')': case '{': case '}': case '#': case '!': case '~':
      return 1;
    default: return 0;
  }
}

static int equal(const char *p, uint64_t n, const char *word) {
  uint64_t i = 0;
  while (word[i]) ++i;
  if (i != n) return 0;
  for (i = 0; i < n; ++i) if (p[i] != word[i]) return 0;
  return 1;
}

static int script_word(const char *p, uint64_t n) {
  static const char *const words[] = {
    "if", "then", "else", "elif", "fi", "for", "while", "until",
    "case", "esac", "do", "done", "in", "function", "select",
  };
  for (uint64_t i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
    if (equal(p, n, words[i])) return 1;
  return 0;
}

static void clear_result(struct oslab_shell_command *command) {
  command->program_name = 0;
  command->program_name_length = 0;
  command->argument_count = 0;
  for (uint64_t i = 0; i < OSLAB_SHELL_ARGUMENT_SLOTS; ++i) {
    command->arguments[i].bytes = 0;
    command->arguments[i].length = 0;
    command->arguments[i].reserved_zero = 0;
  }
}

enum oslab_shell_result oslab_shell_parse(struct oslab_shell_command *command,
                                         uint64_t length) {
  uint64_t cursor = 0, count = 0, total = 0, first = 0, first_length = 0;
  if (!command) return OSLAB_SHELL_BAD_INPUT;
  clear_result(command);
  if (length > sizeof(command->line)) return OSLAB_SHELL_TOO_LONG;
  if (length && command->line[length - 1] == '\n') {
    --length;
    if (length && command->line[length - 1] == '\r') --length;
  }
  if (length >= sizeof(command->line)) return OSLAB_SHELL_TOO_LONG;

  /* 第一遍只做检查，出错时整行原封不动。total 包含每个词末尾的 NUL。 */
  while (cursor < length) {
    while (cursor < length && space((unsigned char)command->line[cursor])) ++cursor;
    if (cursor == length) break;
    uint64_t start = cursor;
    while (cursor < length && !space((unsigned char)command->line[cursor])) {
      unsigned char c = (unsigned char)command->line[cursor];
      if (c < 0x20 || c >= 0x7f || reserved(c)) return OSLAB_SHELL_SYNTAX;
      ++cursor;
    }
    uint64_t size = cursor - start;
    if (count == 0) {
      if (!oslab_valid_file_name(command->line + start, size)) return OSLAB_SHELL_BAD_NAME;
      if (script_word(command->line + start, size)) return OSLAB_SHELL_SYNTAX;
      first = start;
      first_length = size;
    } else if (size > OSLAB_SPAWN_MAXIMUM_ARGUMENT_BYTES_EXCLUDING_NUL) {
      return OSLAB_SHELL_ARG_TOO_LONG;
    }
    if (count >= OSLAB_SPAWN_MAXIMUM_ARGC_INCLUDING_ARGV0)
      return OSLAB_SHELL_TOO_MANY_ARGS;
    if (size + 1 > OSLAB_SPAWN_MAXIMUM_AGGREGATE_ARGUMENT_BYTES_INCLUDING_NULS - total)
      return OSLAB_SHELL_ARG_BYTES;
    total += size + 1;
    ++count;
  }
  if (!count) return OSLAB_SHELL_EMPTY;
  if (equal(command->line + first, first_length, "exit") && count != 1)
    return OSLAB_SHELL_EXIT_ARGS;

  /* 第二遍就地分词。描述符指向 line 内部，spawn 返回前要保留这一行。 */
  cursor = 0;
  uint64_t token = 0;
  command->line[length] = 0;
  while (cursor < length) {
    while (cursor < length && space((unsigned char)command->line[cursor]))
      command->line[cursor++] = 0;
    if (cursor == length) break;
    uint64_t start = cursor;
    while (cursor < length && command->line[cursor] != 0 &&
           !space((unsigned char)command->line[cursor])) ++cursor;
    uint64_t size = cursor - start;
    if (!token) {
      command->program_name = command->line + start;
      command->program_name_length = size;
    } else {
      command->arguments[token - 1].bytes = (uint64_t)(uintptr_t)(command->line + start);
      command->arguments[token - 1].length = (uint32_t)size;
      command->argument_count = token;
    }
    ++token;
  }
  if (equal(command->program_name, command->program_name_length, "exit"))
    return OSLAB_SHELL_EXIT;
  return OSLAB_SHELL_SPAWN;
}
