/* SPDX-License-Identifier: MIT */
/* 用 argv[0] 指定本次操作。每个分支只使用一种选做调用。 */
#include "oslab/file.h"
#include "result.h"
#include <stddef.h>

volatile struct extension_result oslab_extension_result = {.count = UINT64_MAX};
static const char long_name[] =
    "0123456789abcdef0123456789abcdef0123456789abcdef";
_Static_assert(sizeof(long_name) == 49, "48-byte name and NUL");

/* 紧贴记录放两个标记，以便发现超出 56 字节的写入。 */
static struct {
  uint32_t before;
  struct oslab_file_info info;
  uint32_t after;
} box;

static int same(const char *a, const char *b) {
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

static void record(int64_t value) {
  uint64_t i = oslab_extension_result.count;
  if (i < sizeof oslab_extension_result.values / sizeof(int64_t))
    oslab_extension_result.values[i] = value;
  oslab_extension_result.count = i + 1;
}

static struct oslab_file_info *prepare(void) {
  unsigned char *p = (unsigned char *)&box;
  for (unsigned i = 0; i < sizeof box; ++i)
    p[i] = 0xa5;
  return &box.info;
}

static int unchanged(void) {
  const unsigned char *p = (const unsigned char *)&box;
  for (unsigned i = 0; i < sizeof box; ++i)
    if (p[i] != 0xa5)
      return 0;
  return 1;
}

static int matches(const char *name, unsigned length, unsigned bytes) {
  if (box.before != UINT32_C(0xa5a5a5a5) || box.after != UINT32_C(0xa5a5a5a5) ||
      box.info.name_length != length || box.info.file_length != bytes)
    return 0;
  for (unsigned i = 0; i < sizeof box.info.name; ++i)
    if (box.info.name[i] != (i < length ? (unsigned char)name[i] : 0))
      return 0;
  return 1;
}

/* 栈顶前 8 字节可写，后面 48 字节没有映射。先保存原字节，检查后还原。 */
static void cross_end(int stat) {
  volatile uint64_t *tail = (volatile uint64_t *)(OSLAB_USER_STACK_TOP - 8);
  struct oslab_file_info *out = (struct oslab_file_info *)(uintptr_t)tail;
  uint64_t saved = *tail;
  *tail = UINT64_C(0xa5a5a5a5a5a5a5a5);
  record(stat ? oslab_sys_file_stat("seed", 4, out)
              : oslab_sys_file_next(0, out));
  record(*tail == UINT64_C(0xa5a5a5a5a5a5a5a5));
  *tail = saved;
}

int main(int argc, char **argv) {
  if (argc != 1)
    return 1;
  const char *id = argv[0];
  // 4 字节对齐，但从这里开始的 56 字节区间会越过 UINT64_MAX。
  struct oslab_file_info *overflow =
      (struct oslab_file_info *)(uintptr_t)(UINT64_MAX - 3);
  oslab_extension_result.count = 0;
  if (same(id, "stat.info")) {
    record(oslab_sys_file_stat("seed", 4, prepare()));
    record(matches("seed", 4, 3));
    record(oslab_sys_file_stat(long_name, 48, prepare()));
    record(matches(long_name, 48, 0));
  } else if (same(id, "stat.errors")) {
    record(oslab_sys_file_stat("Seed", 4, prepare()));
    record(oslab_sys_file_stat(".bad", 4, &box.info));
    record(oslab_sys_file_stat("seed", 0, &box.info));
    record(oslab_sys_file_stat(long_name, 49, &box.info));
    record(oslab_sys_file_stat(NULL, 4, &box.info));
    record(unchanged());
    cross_end(1);
    record(oslab_sys_file_stat("seed", 4, overflow));
    record(oslab_sys_file_stat("lost", 4, overflow));
  } else if (same(id, "stat.unmounted")) {
    record(oslab_sys_file_stat("seed", 4, prepare()));
    record(unchanged());
  } else if (same(id, "dir.first")) {
    record(oslab_sys_file_next(0, prepare()));
    record(matches("seed", 4, 3));
  } else if (same(id, "dir.holes")) {
    int64_t next = oslab_sys_file_next(1, prepare());
    record(next);
    record(matches(long_name, 48, 0));
    record(oslab_sys_file_next((uint64_t)next, prepare()));
    record(matches("Notes", 5, 2));
  } else if (same(id, "dir.end")) {
    record(oslab_sys_file_next(4, prepare()));
    record(oslab_sys_file_next(5, &box.info));
    record(oslab_sys_file_next(6, &box.info));
    record(oslab_sys_file_next(UINT64_MAX, &box.info));
    record(unchanged());
  } else if (same(id, "dir.empty") || same(id, "dir.unmounted")) {
    record(oslab_sys_file_next(0, prepare()));
    record(unchanged());
  } else if (same(id, "dir.output")) {
    record(oslab_sys_file_next(0, NULL));
    cross_end(0);
    record(oslab_sys_file_next(0, overflow));
    record(oslab_sys_file_next(5, overflow));
  } else if (same(id, "rename.in-place")) {
    char data[3] = {0};
    record(oslab_sys_file_rename("seed", 4, "x", 1));
    record(oslab_sys_file_read("seed", 4, data, sizeof data));
    record(oslab_sys_file_read("x", 1, data, sizeof data));
    record(data[0] == 'a' && data[1] == 'b' && data[2] == 'c');
  } else if (same(id, "rename.same")) {
    record(oslab_sys_file_rename("seed", 4, "seed", 4));
    record(oslab_sys_file_rename("lost", 4, "lost", 4));
  } else if (same(id, "rename.conflict")) {
    record(oslab_sys_file_rename("seed", 4, "Notes", 5));
    record(oslab_sys_file_rename("lost", 4, "x", 1));
  } else if (same(id, "rename.unmounted")) {
    record(oslab_sys_file_rename("seed", 4, "x", 1));
  } else if (same(id, "rename.names")) {
    record(oslab_sys_file_rename("seed", 0, "x", 1));
    record(oslab_sys_file_rename(long_name, 49, "x", 1));
    record(oslab_sys_file_rename(".bad", 4, "x", 1));
    record(oslab_sys_file_rename(NULL, 1, "x", 1));
    record(oslab_sys_file_rename("seed", 4, "x", 0));
    record(oslab_sys_file_rename("seed", 4, long_name, 49));
    record(oslab_sys_file_rename("lost", 4, "a/b", 3));
    record(oslab_sys_file_rename("seed", 4, NULL, 1));
  } else {
    return 2;
  }
  return 0;
}
