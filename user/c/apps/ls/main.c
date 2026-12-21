/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  bool details = argc == 2 && oslab_strcmp(argv[1], "-l") == 0;
  if (argc != 1 && !details) return usage("ls [-l]");

  uint64_t cursor = 0;
  for (;;) {
    struct oslab_file_info info;
    int64_t next = oslab_sys_file_next(cursor, &info);
    if (next == 0) return 0;
    if (next < 0) return file_error("ls", next);
    /* 内核会跳过空槽。正返回值已经是下次的起点，不要再加 1。 */
    if ((uint64_t)next <= cursor || !print_info(&info, details)) return 1;
    cursor = (uint64_t)next;
  }
}
