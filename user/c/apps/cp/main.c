/* SPDX-License-Identifier: MIT */
#include "../command.h"

int main(int argc, char **argv) {
  if (argc != 3) return usage("cp SOURCE NEW");
  int64_t bytes = read_file("cp", argv[1]);
  if (bytes < 0) return 1;

  /* 读完才创建。新名字已经存在时停下，不能覆盖它。 */
  const char *dest = argv[2];
  size_t length = oslab_strlen(dest);
  int64_t rc = oslab_sys_file_create(dest, length);
  if (rc != 0) return file_error("cp", rc);
  rc = oslab_sys_file_write(dest, length, file_bytes, (uint64_t)bytes);
  if (rc == 0) return 0;

  /* 撤销本次创建，免得一次失败占掉一个空槽。 */
  if (oslab_sys_file_delete(dest, length) != 0)
    oslab_write_text("cp: could not remove incomplete copy\n");
  return file_error("cp", rc);
}
