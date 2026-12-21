/* SPDX-License-Identifier: MIT */
/* 只用于宿主自测。标准输入模拟 notes 的原始内容，标准错误记录会修改镜像的操作。 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "oslab/file.h"
#include "oslab/syscall.h"

int64_t oslab_sys_write(int32_t fd, const void *buffer, uint64_t bytes) {
  assert(fd == 1);
  if (getenv("FAIL_OUTPUT")) return -OSLAB_EIO;
  /* 每次最多写 3 字节，确保命令会继续输出余下的部分。 */
  return (int64_t)fwrite(buffer, 1, bytes < 3 ? bytes : 3, stdout);
}

static int valid(const char *name, uint64_t length) {
  assert(length == strlen(name));
  return oslab_valid_file_name(name, length);
}

int64_t oslab_sys_file_read(const char *name, uint64_t length,
                            void *buffer, uint64_t capacity) {
  if (!valid(name, length)) return -OSLAB_EINVAL;
  if (strcmp(name, "notes")) return -OSLAB_ENOENT;
  size_t got = fread(buffer, 1, capacity, stdin);
  return getchar() == EOF ? (int64_t)got : -OSLAB_EMSGSIZE;
}

int64_t oslab_sys_file_create(const char *name, uint64_t length) {
  if (!valid(name, length)) return -OSLAB_EINVAL;
  if (!strcmp(name, "notes")) return -OSLAB_EEXIST;
  if (!strcmp(name, "full")) return -OSLAB_ENOSPC;
  fprintf(stderr, "create %s\n", name);
  return 0;
}

int64_t oslab_sys_file_write(const char *name, uint64_t length,
                             const void *buffer, uint64_t bytes) {
  assert(valid(name, length));
  if (getenv("FAIL_COPY")) return -OSLAB_EIO;
  fwrite(buffer, 1, bytes, stderr);
  return 0;
}

int64_t oslab_sys_file_delete(const char *name, uint64_t length) {
  assert(valid(name, length));
  fprintf(stderr, "delete %s\n", name);
  return 0;
}

int64_t oslab_sys_file_next(uint64_t cursor, struct oslab_file_info *out) {
  if (getenv("NO_EXT")) return -OSLAB_ENOSYS;
  /* 两个文件分别占 0 和 11 号槽，第二个名字占满 48 字节。 */
  if (cursor == 0) {
    *out = (struct oslab_file_info){5, 2, "notes"};
    return 1;
  }
  if (cursor == 1) {
    out->name_length = sizeof out->name;
    out->file_length = 0;
    memcpy(out->name, "0123456789abcdef0123456789abcdef0123456789abcdef", sizeof out->name);
    return 12;
  }
  assert(cursor == 12);
  return 0;
}

int64_t oslab_sys_file_stat(const char *name, uint64_t length, struct oslab_file_info *out) {
  if (getenv("NO_EXT")) return -OSLAB_ENOSYS;
  if (!valid(name, length)) return -OSLAB_EINVAL;
  if (strcmp(name, "notes")) return -OSLAB_ENOENT;
  *out = (struct oslab_file_info){5, 2, "notes"};
  return 0;
}

int64_t oslab_sys_file_rename(const char *old, uint64_t old_length,
                              const char *name, uint64_t length) {
  if (getenv("NO_EXT")) return -OSLAB_ENOSYS;
  if (!valid(old, old_length) || !valid(name, length)) return -OSLAB_EINVAL;
  if (strcmp(old, "notes")) return -OSLAB_ENOENT;
  if (!strcmp(name, "taken")) return -OSLAB_EEXIST;
  fprintf(stderr, "rename %s %s\n", old, name);
  return 0;
}
