/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  if (argc != 2) return usage("touch NAME");
  /* MiniFS 没有时间戳。已有文件只需保留，不能用写空文件代替。 */
  int64_t rc = oslab_sys_file_create(argv[1], oslab_strlen(argv[1]));
  return rc == 0 || rc == -OSLAB_EEXIST ? 0 : file_error("touch", rc);
}
