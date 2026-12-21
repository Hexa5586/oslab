/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  if (argc != 3) return usage("mv OLD NEW");
  /* 只改文件名。即使目录已满也不用再申请一个槽。 */
  int64_t rc = oslab_sys_file_rename(argv[1], oslab_strlen(argv[1]),
                                     argv[2], oslab_strlen(argv[2]));
  return rc == 0 ? 0 : file_error("mv", rc);
}
