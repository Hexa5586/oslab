/* 创建一份 notes，写入后读回来。用 readback 参数运行到这里就结束。
 * 无参数时继续删除、查找、重建。后面的 cat 可以接着读它。 */
#include <stdint.h>
#include "oslab/file.h"
#include "oslab/string.h"
#include "oslab/syscall.h"
#include "oslab_abi.h"

static const char name[] = "notes";
static const uint8_t content[] = "Hello from MiniFS!\n";
static uint8_t readback[64];

static int write_all(const uint8_t *bytes, uint64_t length) {
  uint64_t offset = 0;
  while (offset < length) {
    int64_t written = oslab_sys_write(1, bytes + offset, length - offset);
    if (written <= 0 || (uint64_t)written > length - offset) return -1;
    offset += (uint64_t)written;
  }
  return 0;
}

static int say(const char *text) {
  uint64_t length = 0;
  while (text[length]) ++length;
  return write_all((const uint8_t *)text, length);
}

static int say_integer(int64_t value) {
  char digits[21];
  unsigned start = sizeof(digits);
  uint64_t magnitude = value < 0 ? 0 - (uint64_t)value : (uint64_t)value;
  do {
    digits[--start] = (char)('0' + magnitude % 10);
    magnitude /= 10;
  } while (magnitude);
  if (value < 0) digits[--start] = '-';
  return write_all((const uint8_t *)digits + start, sizeof(digits) - start);
}

static void report_result(const char *api, int64_t actual, int64_t expected) {
  if (say("[files] ") || say(api) || say(" 返回 ") ||
      say_integer(actual) || say("，预期 ") || say_integer(expected)) return;
  (void)say("。\n");
}

static int read_matches(const char *action) {
  int64_t length = oslab_sys_file_read(name, sizeof(name) - 1,
                                      readback, sizeof(readback));
  if (length != (int64_t)(sizeof(content) - 1)) {
    report_result("file_read(notes)", length, sizeof(content) - 1);
    return 0;
  }
  for (uint64_t i = 0; i < sizeof(content) - 1; ++i) {
    if (readback[i] != content[i]) {
      if (say("[files] file_read(notes) 内容偏移 ") || say_integer(i) ||
          say(" 的字节为 ") || say_integer(readback[i]) ||
          say("，预期 ") || say_integer(content[i])) return 0;
      (void)say("。\n");
      return 0;
    }
  }
  return !(say("[files] ") || say(action) || say_integer(length) || say(" 字节\n"));
}

static int create_note(void) {
  int64_t rc = oslab_sys_file_create(name, sizeof(name) - 1);
  if (rc != 0) {
    report_result("file_create(notes)", rc, 0);
    return 0;
  }
  rc = oslab_sys_file_write(name, sizeof(name) - 1, content, sizeof(content) - 1);
  if (rc != 0) {
    report_result("file_write(notes)", rc, 0);
    return 0;
  }
  return 1;
}

int main(int argc, char **argv) {
  if (!create_note()) return 2;
  if (!read_matches("从 notes 读回 ")) return 3;
  if (write_all(readback, sizeof(content) - 1)) return 4;
  if (argc == 2 && oslab_strcmp(argv[1], "readback") == 0) return 0;

  int64_t rc = oslab_sys_file_delete(name, sizeof(name) - 1);
  if (rc != 0) {
    report_result("file_delete(notes)", rc, 0);
    return 6;
  }
  rc = oslab_sys_file_read(name, sizeof(name) - 1, readback, sizeof(readback));
  if (rc != -OSLAB_ENOENT) {
    report_result("file_read(notes)", rc, -OSLAB_ENOENT);
    return 6;
  }
  if (say("[files] 删除后再读，file_read 返回 ") || say_integer(rc) || say("\n"))
    return 7;
  if (!create_note() || !read_matches("重新创建 notes，读回 ")) return 8;
  return 0;
}
