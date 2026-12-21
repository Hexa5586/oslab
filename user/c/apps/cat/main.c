/* SPDX-License-Identifier: MIT */
#include <stdint.h>

#include "oslab/file.h"
#include "oslab/output.h"

#if OSLAB_MINIFS_SLOT_SIZE < 1
#error "MiniFS file capacity must be positive"
#endif

/* 按普通槽的容量在 .bss 里留出空间。大槽中的文件可能装不下。 */
static uint8_t file_buffer[OSLAB_MINIFS_SLOT_SIZE];

int main(int argc, char **argv) {
  if (argc != 2 || argv == 0 || argv[1] == 0) {
    (void)oslab_write_text("usage: cat NAME\n");
    return 2;
  }

  uint64_t name_length = oslab_strlen(argv[1]);
  if (!oslab_valid_file_name(argv[1], name_length)) {
    (void)oslab_write_text("cat: invalid name\n");
    return 1;
  }

  int64_t file_length = oslab_sys_file_read(
      argv[1], name_length, file_buffer, sizeof(file_buffer));
  if (file_length == -OSLAB_ENOENT) {
    (void)oslab_write_text("cat: file not found\n");
    return 1;
  }
  if (file_length == -OSLAB_EMSGSIZE) {
    (void)oslab_write_text("cat: file too large\n");
    return 1;
  }
  if (file_length < 0 || (uint64_t)file_length > sizeof(file_buffer)) {
    (void)oslab_write_text("cat: read failed\n");
    return 1;
  }
  if (!oslab_write_all(file_buffer, (uint64_t)file_length)) {
    (void)oslab_write_text("cat: write failed\n");
    return 1;
  }
  return 0;
}
