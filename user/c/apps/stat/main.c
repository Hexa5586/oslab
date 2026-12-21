/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  if (argc != 2) return usage("stat NAME");
  /* 即使文件超过普通槽容量，取长度也只需一条 56 字节的记录。 */
  struct oslab_file_info info;
  int64_t rc = oslab_sys_file_stat(argv[1], oslab_strlen(argv[1]), &info);
  if (rc != 0) return file_error("stat", rc);
  return print_info(&info, true) ? 0 : 1;
}
