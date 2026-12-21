/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  uint32_t lines = 10;
  if (argc != 2 && !(argc == 4 && oslab_strcmp(argv[1], "-n") == 0 &&
                     parse_count(argv[2], UINT32_MAX, &lines)))
    return usage("head [-n N] NAME");
  int64_t length = read_file("head", argv[argc - 1]);
  if (length < 0) return 1;

  /* 找到第 N 个换行，或读到文件末尾。最后一行没有换行时原样输出。 */
  int64_t end = 0;
  while (end < length && lines > 0) {
    if (file_bytes[end++] == '\n') --lines;
  }
  return oslab_write_all(file_bytes, (uint64_t)end) ? 0 : 1;
}
