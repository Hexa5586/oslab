/* SPDX-License-Identifier: MIT */
#include <stdint.h>
#include "oslab/file.h"
#include "app_internal.h"

int64_t oslab_sys_file_create(const char *name, uint64_t name_length) {
  return oslab_app_invoke(OSLAB_SYS_FILE_CREATE, (uint64_t)(uintptr_t)name,
                          name_length, 0, 0, 0);
}

int64_t oslab_sys_file_delete(const char *name, uint64_t name_length) {
  return oslab_app_invoke(OSLAB_SYS_FILE_DELETE, (uint64_t)(uintptr_t)name,
                          name_length, 0, 0, 0);
}

int64_t oslab_sys_file_read(const char *name, uint64_t name_length,
                            void *buffer, uint64_t capacity) {
  return oslab_app_invoke(OSLAB_SYS_FILE_READ, (uint64_t)(uintptr_t)name,
                          name_length, (uint64_t)(uintptr_t)buffer,
                          capacity, 0);
}

int64_t oslab_sys_file_write(const char *name, uint64_t name_length,
                             const void *buffer, uint64_t length) {
  return oslab_app_invoke(OSLAB_SYS_FILE_WRITE, (uint64_t)(uintptr_t)name,
                          name_length, (uint64_t)(uintptr_t)buffer,
                          length, 0);
}

int64_t oslab_sys_file_next(uint64_t cursor, struct oslab_file_info *out) {
  return oslab_app_invoke(OSLAB_SYS_FILE_NEXT, cursor,
                          (uint64_t)(uintptr_t)out, 0, 0, 0);
}

int64_t oslab_sys_file_stat(const char *name, uint64_t name_length,
                            struct oslab_file_info *out) {
  return oslab_app_invoke(OSLAB_SYS_FILE_STAT, (uint64_t)(uintptr_t)name,
                          name_length, (uint64_t)(uintptr_t)out, 0, 0);
}

int64_t oslab_sys_file_rename(const char *old_name, uint64_t old_length,
                              const char *new_name, uint64_t new_length) {
  return oslab_app_invoke(OSLAB_SYS_FILE_RENAME,
                          (uint64_t)(uintptr_t)old_name, old_length,
                          (uint64_t)(uintptr_t)new_name, new_length, 0);
}
