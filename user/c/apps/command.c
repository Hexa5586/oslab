/* SPDX-License-Identifier: MIT */
#include "command.h"

int usage(const char *syntax) {
  oslab_write_text("usage: ");
  oslab_write_text(syntax);
  oslab_write_text("\n");
  return 2;
}

int file_error(const char *command, int64_t error) {
  const char *reason;
  switch (error) {
    case -OSLAB_ENOENT: reason = "file not found"; break;
    case -OSLAB_EEXIST: reason = "file already exists"; break;
    case -OSLAB_EINVAL: reason = "invalid name or argument"; break;
    case -OSLAB_ENOSPC: reason = "no free file slot"; break;
    case -OSLAB_EMSGSIZE:
    case -OSLAB_EFBIG: reason = "file too large"; break;
    case -OSLAB_ENOSYS: reason = "当前内核还没有实现这条命令需要的选做文件接口。"; break;
    default: reason = "file operation failed"; break;
  }
  oslab_write_text(command);
  oslab_write_text(": ");
  oslab_write_text(reason);
  oslab_write_text("\n");
  return 1;
}

/* 读文件的程序各有自己的 .bss。102400 字节的数组不能放在 64 KiB 的用户栈上。 */
uint8_t file_bytes[OSLAB_MINIFS_SLOT_SIZE];

int64_t read_file(const char *command, const char *name) {
  int64_t count = oslab_sys_file_read(name, oslab_strlen(name), file_bytes, sizeof file_bytes);
  if (count >= 0 && (uint64_t)count <= sizeof file_bytes) return count;
  file_error(command, count);
  return -1;
}

bool parse_count(const char *text, uint32_t limit, uint32_t *out) {
  if (!*text) return false;
  /* 上一轮结果最多 32 位，先在 64 位里乘十，检查后再缩回去。 */
  uint64_t value = 0;
  for (; *text; ++text) {
    if (*text < '0' || *text > '9') return false;
    value = value * 10 + (*text - '0');
    if (value > limit) return false;
  }
  *out = (uint32_t)value;
  return true;
}

bool print_count(uint64_t number) {
  char digits[20];
  size_t start = sizeof digits;
  do {
    digits[--start] = (char)('0' + number % 10);
    number /= 10;
  } while (number);
  return oslab_write_all(digits + start, sizeof digits - start);
}

bool print_info(const struct oslab_file_info *info, bool long_form) {
  /* 正好 48 字节的名字后面没有结束符。按实际长度检查和写出。 */
  if (!oslab_valid_file_name((const char *)info->name, info->name_length)) return false;
  if (long_form && (!print_count(info->file_length) || !oslab_write_text(" "))) return false;
  return oslab_write_all(info->name, info->name_length) && oslab_write_text("\n");
}
